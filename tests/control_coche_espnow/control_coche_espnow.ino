/*
 * Control inalámbrico ESP-NOW del Coche RC (Esclavo ESP-32D)
 * Arma el ESC en neutro (2 s) al arrancar y aplica las consignas recibidas desde los dos joysticks (-512..512).
 *
 * Instalación física (alineada con AGENTS.md):
 *   - ESC LRP AI Runner Reverse V2.09 (Tracción):
 *       * Señal -> GPIO 18 (cable Blanco, PWM hardware 50 Hz)
 *       * Rojo  -> 5V del ESP32 (SOLO sin USB conectado; desconectar si usas USB)
 *       * Negro -> GND común del ESP32
 *   - Puente H L298N (Dirección con PWM en ENA):
 *       * QUITAR el jumper de ENA en el L298N
 *       * ENA -> GPIO 25 (PWM velocidad/par de giro)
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
// 1. PINES Y CONFIGURACIÓN HARDWARE
// ============================================================================
#define PIN_ESC        18  // Cable BLANCO del ESC LRP (PWM hardware 50 Hz)
#define PIN_STEER_ENA  25  // Habilitación PWM del puente H L298N (quitar jumper ENA)
#define PIN_STEER_IN1  26  // Sentido giro izquierda del L298N (digital)
#define PIN_STEER_IN2  27  // Sentido giro derecha del L298N (digital)

#define ESC_FREQ_HZ    50  // Frecuencia estándar de servomotor/ESC (período 20 ms)
#define ESC_RES_BITS   14  // Resolución de 14 bits (0..16383)
#define ESC_LEDC_CH    6   // Canal LEDC en core 2.x (evita colisión con analogWrite)
#define NEUTRO         1500

#define ESPNOW_CHANNEL 1   // Canal WiFi fijo sincronizado con el Maestro

// ============================================================================
// 2. PARÁMETROS DE ADAPTACIÓN JOYSTICK (-512..512) -> PWM Y SEGURIDAD
// ============================================================================
#define JOY_MIN             -512 // Límite mínimo enviado por el Maestro
#define JOY_MAX              512 // Límite máximo enviado por el Maestro
#define JOY_ZONA_MUERTA       60 // Banda muerta (~12 %) para asegurar neutro estable sin zumbido
#define ESC_MIN_ADELANTE    1545 // Pulso mínimo útil de avance (evita zumbido de bloqueo cerca de 1500 us)
#define ESC_MAX_ADELANTE    1750 // Límite seguro avance (us)
#define ESC_MIN_ATRAS       1440 // Pulso inicial útil de freno/reversa
#define ESC_MAX_ATRAS       1220 // Límite seguro marcha atrás (us)
#define STEER_MIN_PWM        130 // PWM mínimo en ENA para vencer fricción estática y caída de tensión del L298N
#define STEER_MAX_PWM        180 // Límite de PWM en ENA (< 200) para proteger el motor DC
#define STEER_MAX_ON_TIME_MS 600 // Timeout continuo en tope mecánico (ms)
#define ESP_NOW_TIMEOUT_MS   300 // Failsafe: pasa a reposo si no llegan datos en 300 ms

// ============================================================================
// 3. TRAMAS DE COMUNICACIÓN ESP-NOW (SINCRONIZADAS CON EL MAESTRO)
// ============================================================================
// Trama recibida desde el Maestro (Joysticks)
struct __attribute__((packed)) JoystickPacket {
  int16_t  ejeX;      // Valor mapeado eje X (-512..512, centro en 0)
  int16_t  ejeY;      // Valor mapeado eje Y (-512..512, centro en 0)
  uint32_t timestamp; // Marca de tiempo del maestro en milisegundos
};

// Trama de eco devuelta al Maestro para verificar valores aplicados y RTT
struct __attribute__((packed)) SlaveEchoPacket {
  int16_t  ejeX;      // Eje X recibido por el esclavo (-512..512)
  int16_t  ejeY;      // Eje Y recibido por el esclavo (-512..512)
  int16_t  pulsoEsc;  // Pulso PWM aplicado al ESC (us)
  int8_t   dirSteer;  // Dirección aplicada (-1 izq, 0 centro, +1 der)
  uint8_t  pwmSteer;  // PWM aplicado a ENA del L298N (0..180)
  uint32_t timestamp; // Eco del timestamp del maestro para medir RTT (ms)
};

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
// 4. FUNCIONES DE ACTUACIÓN (ESC Y DIRECCIÓN L298N)
// ============================================================================
// Configura el canal LEDC a 50 Hz para controlar el ESC LRP
void configurarESC() {
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcAttach(PIN_ESC, ESC_FREQ_HZ, ESC_RES_BITS);
#else
  ledcSetup(ESC_LEDC_CH, ESC_FREQ_HZ, ESC_RES_BITS);
  ledcAttachPin(PIN_ESC, ESC_LEDC_CH);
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
  analogWrite(PIN_STEER_ENA, 0);
}

// Gira a la izquierda modulando el par/velocidad mediante PWM en ENA
void girarIzquierda(uint8_t pwm) {
  digitalWrite(PIN_STEER_IN1, HIGH);
  digitalWrite(PIN_STEER_IN2, LOW);
  analogWrite(PIN_STEER_ENA, pwm);
}

// Gira a la derecha modulando el par/velocidad mediante PWM en ENA
void girarDerecha(uint8_t pwm) {
  digitalWrite(PIN_STEER_IN1, LOW);
  digitalWrite(PIN_STEER_IN2, HIGH);
  analogWrite(PIN_STEER_ENA, pwm);
}

// ============================================================================
// 5. RECEPCIÓN ESP-NOW Y CONTROL EN TIEMPO REAL
// ============================================================================
// Callback ejecutado al recibir una trama de los joysticks desde el Maestro
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *incomingData, int len) {
  if (len == sizeof(JoystickPacket)) {
    portENTER_CRITICAL_ISR(&muxRx);
    memcpy(&datosJoystick, incomingData, sizeof(JoystickPacket));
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
    portENTER_CRITICAL_ISR(&muxRx);
    memcpy(&datosJoystick, incomingData, sizeof(JoystickPacket));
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

// Traduce los valores recibidos (-512..512) a consignas de ESC y L298N con zona muerta segura
void aplicarControlJoystick(const struct JoystickPacket &pkt) {
  // 1. Tracción (Eje Y -> Pulso PWM 50 Hz para el ESC LRP, saltando la zona de zumbido cerca de 1500 us)
  int16_t y = constrain(pkt.ejeY, (int16_t)JOY_MIN, (int16_t)JOY_MAX);
  if (y > JOY_ZONA_MUERTA) {
    int pulso = map(y, JOY_ZONA_MUERTA, JOY_MAX, ESC_MIN_ADELANTE, ESC_MAX_ADELANTE);
    fijarESC(pulso);
  } else if (y < -JOY_ZONA_MUERTA) {
    int pulso = map(y, -JOY_ZONA_MUERTA, JOY_MIN, ESC_MIN_ATRAS, ESC_MAX_ATRAS);
    fijarESC(pulso);
  } else {
    fijarESC(NEUTRO);
  }

  // 2. Dirección (Eje X -> ENA por PWM [STEER_MIN_PWM..STEER_MAX_PWM] + IN1/IN2 digitales, con timeout)
  int16_t x        = constrain(pkt.ejeX, (int16_t)JOY_MIN, (int16_t)JOY_MAX);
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

// Registra al Maestro como peer tras recibir su primer paquete y le devuelve el eco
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
    eco.ejeX      = pkt.ejeX;
    eco.ejeY      = pkt.ejeY;
    eco.pulsoEsc  = (int16_t)ultimoPulsoEsc;
    eco.dirSteer  = dirActual;
    eco.pwmSteer  = ultimoPwmSteer;
    eco.timestamp = pkt.timestamp;
    esp_now_send(macMaestro, (const uint8_t *)&eco, sizeof(eco));
  }
}

// ============================================================================
// 6. CONFIGURACIÓN INICIAL (SETUP)
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== CONTROL COCHE RC POR ESP-NOW (ESCLAVO ESP-32D) ===");

  // Configura los pines del L298N en reposo seguro
  pinMode(PIN_STEER_ENA, OUTPUT);
  pinMode(PIN_STEER_IN1, OUTPUT);
  pinMode(PIN_STEER_IN2, OUTPUT);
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
    Serial.println("[OK] ESP-NOW Esclavo listo esperando ordenes.");
  }
}

// ============================================================================
// 7. BUCLE PRINCIPAL (CONTROL, FAILSAFE Y MONITOR SERIE)
// ============================================================================
void loop() {
  uint32_t ahora = millis();

  // Aplica la nueva orden recibida y devuelve el eco al Maestro
  if (hayDatosNuevos) {
    JoystickPacket pkt;
    portENTER_CRITICAL(&muxRx);
    hayDatosNuevos = false;
    pkt = datosJoystick;
    portEXIT_CRITICAL(&muxRx);

    failsafeActivo = false;
    aplicarControlJoystick(pkt);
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

  // Impresión periódica mínima cada 500 ms con lo recibido y lo aplicado
  if (ahora - ultimoLogMs >= 500) {
    ultimoLogMs = ahora;
    if (ultimoPaqueteMs > 0) {
      JoystickPacket pktLog;
      portENTER_CRITICAL(&muxRx);
      pktLog = datosJoystick;
      portEXIT_CRITICAL(&muxRx);

      Serial.print("RX X:");
      Serial.print(pktLog.ejeX);
      Serial.print(" Y:");
      Serial.print(pktLog.ejeY);
      Serial.print(" | ESC:");
      Serial.print(ultimoPulsoEsc);
      Serial.print("us Dir:");
      Serial.print(dirActual);
      Serial.print("(");
      Serial.print(ultimoPwmSteer);
      Serial.println(")");
    }
  }
}
