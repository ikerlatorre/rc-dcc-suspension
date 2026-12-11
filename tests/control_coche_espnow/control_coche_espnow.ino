/*
 * Control inalámbrico ESP-NOW del Coche RC (Esclavo ESP-32D)
 * Arma el ESC en neutro (2 s) al arrancar y procesa en dos columnas independientes
 * las consignas de Dirección (Steering) y Tracción (Powertrain) recibidas (-512..512).
 *
 * Instalación física (alineada con AGENTS.md):
 *   - ESC LRP AI Runner Reverse V2.09 (Tracción):
 *       * Señal -> GPIO 18 (cable Blanco, PWM hardware 50 Hz, Canal LEDC 0)
 *       * Rojo  -> 5V del ESP32 (SOLO sin USB conectado; desconectar si usas USB)
 *       * Negro -> GND común del ESP32
 *   - Puente H L298N (Dirección con PWM en ENA):
 *       * QUITAR el jumper de ENA en el L298N
 *       * ENA -> GPIO 25 (PWM hardware LEDC 1 kHz, Canal LEDC 2)
 *       * IN1 -> GPIO 26 (sentido izquierda, digital)
 *       * IN2 -> GPIO 27 (sentido derecha, digital)
 *
 * ADVERTENCIA DE SEGURIDAD:
 *   - Coloca el coche con las RUEDAS EN EL AIRE para las primeras pruebas.
 *   - NUNCA conectes los 9.6 V de la batería directamente al ESP32.
 *   - Une todas las masas (GND batería 9.6 V, cable Negro ESC, GND L298N y GND ESP32).
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ============================================================================
// 1. PINES Y CONFIGURACIÓN HARDWARE (CANALES LEDC AISLADOS)
// ============================================================================
#define PIN_ESC            18   // Cable BLANCO del ESC LRP (PWM hardware 50 Hz)
#define PIN_STEER_ENA      25   // Habilitación PWM del puente H L298N (quitar jumper ENA)
#define PIN_STEER_IN1      26   // Sentido giro izquierda del L298N (digital)
#define PIN_STEER_IN2      27   // Sentido giro derecha del L298N (digital)

// Canal LEDC dedicado exclusivamente a Tracción (ESC)
#define ESC_FREQ_HZ        50   // Frecuencia estándar de servomotor/ESC (período 20 ms)
#define ESC_RES_BITS       14   // Resolución de 14 bits (0..16383)
#define ESC_LEDC_CH        0    // Canal LEDC 0 (Timer exclusivo para 50 Hz)
#define NEUTRO             1500

// Canal LEDC dedicado exclusivamente a Dirección (L298N ENA, separado de ESC)
#define STEER_PWM_FREQ_HZ  1000 // Frecuencia PWM puente H L298N (1 kHz)
#define STEER_PWM_RES_BITS 8    // Resolución de 8 bits (0..255)
#define STEER_LEDC_CH      2    // Canal LEDC 2 (Timer separado del ESC)

#define ESPNOW_CHANNEL     1    // Canal WiFi fijo sincronizado con el Maestro

// ============================================================================
// 2. PARÁMETROS DE ADAPTACIÓN JOYSTICK (-512..512) -> PWM Y SEGURIDAD
// ============================================================================
#define JOY_MIN             -512 // Límite mínimo enviado por el Maestro
#define JOY_MAX              512 // Límite máximo enviado por el Maestro
#define JOY_ZONA_MUERTA       60 // Banda muerta (~12 %) para asegurar neutro estable sin zumbido
#define ESC_MIN_ADELANTE    1545 // Pulso mínimo útil de avance (evita zumbido cerca de 1500 us)
#define ESC_MAX_ADELANTE    1750 // Límite seguro avance (us)
#define ESC_MIN_ATRAS       1350 // Pulso inicial útil de freno/reversa (coherente con test_movimiento.ino)
#define ESC_MAX_ATRAS       1000 // Marcha atrás máxima del ESC LRP (us)
#define STEER_MIN_PWM        130 // PWM mínimo en ENA para vencer fricción estática y caída del L298N
#define STEER_MAX_PWM        180 // Límite de PWM en ENA (< 200) para proteger el motor DC
#define STEER_MAX_ON_TIME_MS 600 // Timeout continuo en tope mecánico (ms)
#define ESP_NOW_TIMEOUT_MS   300 // Failsafe: pasa a reposo si no llegan datos en 300 ms

// ============================================================================
// 3. TRAMAS DE COMUNICACIÓN ESP-NOW EN DOS COLUMNAS AISLADAS
// ============================================================================
#define PACKET_MAGIC_CTRL 0xA55A // Cabecera fija Maestro -> Esclavo
#define PACKET_MAGIC_ECHO 0x5AA5 // Cabecera fija Esclavo -> Maestro
#define ID_COL_DIRECCION  0x01   // ID exclusivo Columna 1: Dirección (Steering)
#define ID_COL_TRACCION   0x02   // ID exclusivo Columna 2: Tracción (Powertrain)

// Columna 1: Información exclusiva de DIRECCIÓN (Steering)
struct __attribute__((packed)) ColumnaDireccion {
  uint8_t id;       // Siempre ID_COL_DIRECCION (0x01)
  int16_t consigna; // Consigna dirección (-512..512, centro 0)
};

// Columna 2: Información exclusiva de TRACCIÓN (Powertrain)
struct __attribute__((packed)) ColumnaTraccion {
  uint8_t id;       // Siempre ID_COL_TRACCION (0x02)
  int16_t consigna; // Consigna tracción (-512..512, centro 0)
};

// Trama Maestro -> Esclavo (15 bytes)
struct __attribute__((packed)) JoystickPacket {
  uint16_t         magic;     // PACKET_MAGIC_CTRL
  uint16_t         seq;       // Número de secuencia
  ColumnaDireccion direccion; // Columna 1 (solo Dirección)
  ColumnaTraccion  traccion;  // Columna 2 (solo Tracción)
  uint32_t         timestamp; // Marca de tiempo del maestro (ms)
  uint8_t          checksum;  // XOR de los bytes previos
};

// Trama de eco Esclavo -> Maestro (17 bytes)
struct __attribute__((packed)) SlaveEchoPacket {
  uint16_t magic;       // PACKET_MAGIC_ECHO
  uint16_t seq;         // Eco de secuencia
  int16_t  dirConsigna; // Columna 1 recibida (Dirección)
  int8_t   dirSteer;    // Dirección aplicada (-1 izq, 0 centro, +1 der)
  uint8_t  pwmSteer;    // PWM aplicado a ENA del L298N (0..180)
  int16_t  pwrConsigna; // Columna 2 recibida (Tracción)
  int16_t  pulsoEsc;    // Pulso PWM aplicado al ESC (us)
  uint32_t timestamp;   // Eco del timestamp del maestro para RTT (ms)
  uint8_t  checksum;    // XOR de los bytes previos
};

// Calcula checksum XOR de todos los bytes previos al campo checksum
uint8_t calcularChecksum(const uint8_t *datos, size_t lenSinChecksum) {
  uint8_t cs = 0;
  for (size_t i = 0; i < lenSinChecksum; i++) {
    cs ^= datos[i];
  }
  return cs;
}

// Variables de estado del enlace y de los actuadores
JoystickPacket datosJoystick;
volatile bool     hayDatosNuevos     = false;
volatile uint32_t ultimoPaqueteMs    = 0;
uint8_t           macMaestro[6]      = {0};
volatile bool     macMaestroConocida = false;
bool              maestroRegistrado  = false;
portMUX_TYPE      muxRx              = portMUX_INITIALIZER_UNLOCKED;

int      ultimoPulsoEsc   = -1;    // Inicializado en -1 para forzar el armado inicial en NEUTRO
int8_t   dirActual        = 0;     // -1 izquierda, 0 centro, +1 derecha
uint8_t  ultimoPwmSteer   = 0;
uint32_t tiempoInicioGiro = 0;
uint32_t ultimoLogMs      = 0;
bool     failsafeActivo   = false;

// ============================================================================
// 4. FUNCIONES DE ACTUACIÓN (LEDC SEPARADOS PARA ESC Y DIRECCIÓN L298N)
// ============================================================================
// Configura el canal LEDC exclusivo a 50 Hz para controlar el ESC LRP
void configurarESC() {
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcAttachChannel(PIN_ESC, ESC_FREQ_HZ, ESC_RES_BITS, ESC_LEDC_CH);
#else
  ledcSetup(ESC_LEDC_CH, ESC_FREQ_HZ, ESC_RES_BITS);
  ledcAttachPin(PIN_ESC, ESC_LEDC_CH);
#endif
}

// Configura el canal LEDC exclusivo a 1 kHz para el pin ENA del puente H L298N
void configurarDireccionPWM() {
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcAttachChannel(PIN_STEER_ENA, STEER_PWM_FREQ_HZ, STEER_PWM_RES_BITS, STEER_LEDC_CH);
#else
  ledcSetup(STEER_LEDC_CH, STEER_PWM_FREQ_HZ, STEER_PWM_RES_BITS);
  ledcAttachPin(PIN_STEER_ENA, STEER_LEDC_CH);
#endif
}

// Escribe el PWM en el canal LEDC dedicado de dirección (sin usar analogWrite)
void fijarPwmDireccion(uint8_t pwm) {
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcWrite(PIN_STEER_ENA, pwm);
#else
  ledcWrite(STEER_LEDC_CH, pwm);
#endif
}

// Envía el ancho de pulso (1000..2000 us) al ESC solo si ha cambiado
void fijarESC(int pulso_us) {
  pulso_us = constrain(pulso_us, 1000, 2000);
  if (pulso_us == ultimoPulsoEsc) {
    return;
  }

  uint32_t duty = (uint32_t)pulso_us * ((1UL << ESC_RES_BITS) - 1UL) / 20000UL;
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcWrite(PIN_ESC, duty);
#else
  ledcWrite(ESC_LEDC_CH, duty);
#endif
  ultimoPulsoEsc = pulso_us;
}

// Detiene el motor DC de dirección y corta el PWM en ENA
void pararDireccion() {
  digitalWrite(PIN_STEER_IN1, LOW);
  digitalWrite(PIN_STEER_IN2, LOW);
  fijarPwmDireccion(0);
}

// Gira a la izquierda modulando el par/velocidad mediante PWM en ENA
void girarIzquierda(uint8_t pwm) {
  digitalWrite(PIN_STEER_IN1, HIGH);
  digitalWrite(PIN_STEER_IN2, LOW);
  fijarPwmDireccion(pwm);
}

// Gira a la derecha modulando el par/velocidad mediante PWM en ENA
void girarDerecha(uint8_t pwm) {
  digitalWrite(PIN_STEER_IN1, LOW);
  digitalWrite(PIN_STEER_IN2, HIGH);
  fijarPwmDireccion(pwm);
}

// ============================================================================
// 5. RECEPCIÓN ESP-NOW Y CONTROL EN DOS COLUMNAS INDEPENDIENTES
// ============================================================================
// Valida cabecera, IDs de columnas, checksum y rango antes de aceptar la trama
bool validarTramaJoystick(const struct JoystickPacket &pkt) {
  if (pkt.magic != PACKET_MAGIC_CTRL) return false;
  if (pkt.direccion.id != ID_COL_DIRECCION) return false;
  if (pkt.traccion.id != ID_COL_TRACCION) return false;
  if (pkt.checksum != calcularChecksum((const uint8_t *)&pkt, sizeof(JoystickPacket) - 1)) return false;
  if (pkt.direccion.consigna < JOY_MIN || pkt.direccion.consigna > JOY_MAX) return false;
  if (pkt.traccion.consigna < JOY_MIN || pkt.traccion.consigna > JOY_MAX) return false;
  return true;
}

// Callback ejecutado al recibir una trama de los joysticks desde el Maestro
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *incomingData, int len) {
  if (len == sizeof(JoystickPacket)) {
    JoystickPacket tmp;
    memcpy(&tmp, incomingData, sizeof(JoystickPacket));
    if (!validarTramaJoystick(tmp)) {
      return;
    }

    portENTER_CRITICAL_ISR(&muxRx);
    datosJoystick = tmp;
    if (!macMaestroConocida && recv_info != nullptr) {
      memcpy(macMaestro, recv_info->src_addr, 6);
      macMaestroConocida = true;
    }
    ultimoPaqueteMs = millis();
    hayDatosNuevos  = true;
    portEXIT_CRITICAL_ISR(&muxRx);
  }
}
#else
void onDataRecv(const uint8_t *mac_addr, const uint8_t *incomingData, int len) {
  if (len == sizeof(JoystickPacket)) {
    JoystickPacket tmp;
    memcpy(&tmp, incomingData, sizeof(JoystickPacket));
    if (!validarTramaJoystick(tmp)) {
      return;
    }

    portENTER_CRITICAL_ISR(&muxRx);
    datosJoystick = tmp;
    if (!macMaestroConocida && mac_addr != nullptr) {
      memcpy(macMaestro, mac_addr, 6);
      macMaestroConocida = true;
    }
    ultimoPaqueteMs = millis();
    hayDatosNuevos  = true;
    portEXIT_CRITICAL_ISR(&muxRx);
  }
}
#endif

// Columna 2 aislada: procesa exclusivamente la consigna de TRACCIÓN (Powertrain -> ESC)
void aplicarColumnaTraccion(const struct ColumnaTraccion &col) {
  if (col.id != ID_COL_TRACCION) {
    return;
  }

  int16_t y = constrain(col.consigna, (int16_t)JOY_MIN, (int16_t)JOY_MAX);
  if (y > JOY_ZONA_MUERTA) {
    int pulso = map(y, JOY_ZONA_MUERTA, JOY_MAX, ESC_MIN_ADELANTE, ESC_MAX_ADELANTE);
    fijarESC(pulso);
  } else if (y < -JOY_ZONA_MUERTA) {
    int pulso = map(y, -JOY_ZONA_MUERTA, JOY_MIN, ESC_MIN_ATRAS, ESC_MAX_ATRAS);
    fijarESC(pulso);
  } else {
    fijarESC(NEUTRO);
  }
}

// Columna 1 aislada: procesa exclusivamente la consigna de DIRECCIÓN (Steering -> L298N)
void aplicarColumnaDireccion(const struct ColumnaDireccion &col) {
  if (col.id != ID_COL_DIRECCION) {
    return;
  }

  int16_t x        = constrain(col.consigna, (int16_t)JOY_MIN, (int16_t)JOY_MAX);
  int8_t  nuevaDir = 0;
  uint8_t pwmGiro  = 0;

  if (x < -JOY_ZONA_MUERTA) {
    nuevaDir = -1;
    pwmGiro  = (uint8_t)map(x, -JOY_ZONA_MUERTA, JOY_MIN, STEER_MIN_PWM, STEER_MAX_PWM);
  } else if (x > JOY_ZONA_MUERTA) {
    nuevaDir = 1;
    pwmGiro  = (uint8_t)map(x, JOY_ZONA_MUERTA, JOY_MAX, STEER_MIN_PWM, STEER_MAX_PWM);
  }

  if (nuevaDir == 0) {
    pararDireccion();
    dirActual        = 0;
    ultimoPwmSteer   = 0;
    tiempoInicioGiro = 0;
    return;
  }

  if (nuevaDir != dirActual) {
    dirActual        = nuevaDir;
    tiempoInicioGiro = millis();
  }

  if (millis() - tiempoInicioGiro >= STEER_MAX_ON_TIME_MS) {
    // Corte por timeout para evitar bloqueo térmico en topes mecánicos
    pararDireccion();
    ultimoPwmSteer = 0;
  } else if (nuevaDir < 0) {
    girarIzquierda(pwmGiro);
    ultimoPwmSteer = pwmGiro;
  } else {
    girarDerecha(pwmGiro);
    ultimoPwmSteer = pwmGiro;
  }
}

// Registra al Maestro como peer tras recibir su primer paquete y le devuelve el eco validado
void enviarEcoMaestro(const struct JoystickPacket &pkt) {
  if (macMaestroConocida && !maestroRegistrado) {
    if (!esp_now_is_peer_exist(macMaestro)) {
      esp_now_peer_info_t peerMaestro = {};
      memcpy(peerMaestro.peer_addr, macMaestro, 6);
      peerMaestro.channel = ESPNOW_CHANNEL;
      peerMaestro.encrypt = false;
      if (esp_now_add_peer(&peerMaestro) == ESP_OK) {
        maestroRegistrado = true;
      }
    } else {
      maestroRegistrado = true;
    }
  }

  if (maestroRegistrado) {
    SlaveEchoPacket eco;
    eco.magic       = PACKET_MAGIC_ECHO;
    eco.seq         = pkt.seq;
    eco.dirConsigna = pkt.direccion.consigna;
    eco.dirSteer    = dirActual;
    eco.pwmSteer    = ultimoPwmSteer;
    eco.pwrConsigna = pkt.traccion.consigna;
    eco.pulsoEsc    = (int16_t)ultimoPulsoEsc;
    eco.timestamp   = pkt.timestamp;
    eco.checksum    = calcularChecksum((const uint8_t *)&eco, sizeof(SlaveEchoPacket) - 1);
    esp_now_send(macMaestro, (const uint8_t *)&eco, sizeof(eco));
  }
}

// ============================================================================
// 6. CONFIGURACIÓN INICIAL (SETUP)
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== CONTROL COCHE RC POR ESP-NOW (ESCLAVO ESP-32D, 2 COLUMNAS) ===");

  // Configura los pines del L298N con canal LEDC aislado y en reposo seguro
  pinMode(PIN_STEER_IN1, OUTPUT);
  pinMode(PIN_STEER_IN2, OUTPUT);
  configurarDireccionPWM();
  pararDireccion();

  // Configura y arma el ESC LRP en neutro obligatorio (1500 us durante 2 s)
  configurarESC();
  fijarESC(NEUTRO);
  Serial.println("Armando ESC en neutro (1500 us, 2 s)...");
  delay(2000);

  // Inicializa WiFi en modo estación (sin ahorro energético) y ESP-NOW
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);

  Serial.print("MAC Esclavo (ESP-32D): ");
  Serial.println(WiFi.macAddress());

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERROR] Fallo al inicializar ESP-NOW en Esclavo");
  } else {
    esp_now_register_recv_cb(onDataRecv);
    Serial.println("[OK] ESP-NOW Esclavo listo esperando tramas en 2 columnas.");
  }
}

// ============================================================================
// 7. BUCLE PRINCIPAL (CONTROL EN 2 COLUMNAS, FAILSAFE Y MONITOR SERIE)
// ============================================================================
void loop() {
  uint32_t ahora = millis();

  // Procesa cada columna por separado y devuelve el eco al Maestro
  if (hayDatosNuevos) {
    JoystickPacket pkt;
    portENTER_CRITICAL(&muxRx);
    hayDatosNuevos = false;
    pkt = datosJoystick;
    portEXIT_CRITICAL(&muxRx);

    failsafeActivo = false;
    aplicarColumnaTraccion(pkt.traccion);
    aplicarColumnaDireccion(pkt.direccion);
    enviarEcoMaestro(pkt);
  }

  // Failsafe por pérdida de señal ESP-NOW (> 300 ms sin paquetes)
  if ((ultimoPaqueteMs > 0) && (ahora - ultimoPaqueteMs > ESP_NOW_TIMEOUT_MS)) {
    if (!failsafeActivo) {
      failsafeActivo   = true;
      fijarESC(NEUTRO);
      pararDireccion();
      dirActual        = 0;
      ultimoPwmSteer   = 0;
      tiempoInicioGiro = 0;
      Serial.println("[WARN] Failsafe ESP-NOW: sin senal -> neutro y direccion parada.");
    }
  }

  // Impresión periódica mínima cada 500 ms separada en 2 columnas
  if (ahora - ultimoLogMs >= 500) {
    ultimoLogMs = ahora;
    if (ultimoPaqueteMs > 0) {
      JoystickPacket pktLog;
      portENTER_CRITICAL(&muxRx);
      pktLog = datosJoystick;
      portEXIT_CRITICAL(&muxRx);

      Serial.print("RX [DIR]:");
      Serial.print(pktLog.direccion.consigna);
      Serial.print(" Dir:");
      Serial.print(dirActual);
      Serial.print("(");
      Serial.print(ultimoPwmSteer);
      Serial.print(") || [PWR]:");
      Serial.print(pktLog.traccion.consigna);
      Serial.print(" ESC:");
      Serial.print(ultimoPulsoEsc);
      Serial.println("us");
    }
  }
}
