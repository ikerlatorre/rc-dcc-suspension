/*
 * Control inalámbrico ESP-NOW del Coche RC (Esclavo ESP-32D)
 * SIN secuencia inicial de movimientos: arma el ESC en neutro (2 s) y escucha órdenes del Joystick.
 *
 * Instalación física:
 *   - ESC LRP AI Runner Reverse V2.09 (Tracción): GPIO 18 (cable Blanco)
 *       * Rojo  -> 5V del ESP32 (SOLO sin USB conectado; desconectar si usas USB)
 *       * Negro -> GND común del ESP32
 *   - L298N (Dirección con jumper ENA puesto, solo 2 señales):
 *       * IN1 -> GPIO 26 (giro izquierda por PWM directo)
 *       * IN2 -> GPIO 27 (giro derecha por PWM directo)
 *       * Jumper ENA colocado en el L298N (no se usa GPIO 25)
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
#define PIN_STEER_IN1  26  // Entrada IN1 del puente H L298N (Izquierda)
#define PIN_STEER_IN2  27  // Entrada IN2 del puente H L298N (Derecha)

#define ESC_FREQ_HZ    50
#define ESC_RES_BITS   14  // Resolución de 14 bits (0..16383)
#define ESC_LEDC_CH    6   // Canal 6 en core 2.x (evita colisión con analogWrite)
#define NEUTRO         1500

#define ESPNOW_CHANNEL 1   // Canal fijo sincronizado con el Maestro para mínima latencia

// ============================================================================
// 2. PARÁMETROS DE ADAPTACIÓN JOYSTICK -> PWM Y SEGURIDAD
// ============================================================================
#define JOY_CENTRO           2048  // Centro nominal enviado por el Maestro (0..4095)
#define JOY_ZONA_MUERTA      250   // Banda muerta ampliada para reducir sensibilidad
#define ESC_MAX_ADELANTE     1750  // Límite seguro avance (us)
#define ESC_MAX_ATRAS        1220  // Límite seguro marcha atrás (us)
#define STEER_MAX_PWM        180   // Límite de PWM (< 200) para proteger motor DC
#define STEER_MAX_ON_TIME_MS 600   // Timeout continuo en tope mecánico (ms)
#define ESP_NOW_TIMEOUT_MS   300   // Failsafe: corta si no llegan datos en 300 ms

// Trama ESP-NOW compartida entre Maestro (Joystick) y Esclavo (Coche RC)
struct __attribute__((packed)) JoystickPacket {
  int16_t  ejeX;      // Valor analógico eje X (0..4095)
  int16_t  ejeY;      // Valor analógico eje Y (0..4095)
  uint8_t  pulsador;  // Estado del pulsador (1 = pulsado, 0 = suelto)
  uint32_t timestamp; // Marca de tiempo del maestro en milisegundos
};

// Trama de eco devuelta al Maestro con los datos recibidos y estado aplicado
struct __attribute__((packed)) SlaveEchoPacket {
  int16_t  ejeX;      // Eje X recibido por el esclavo
  int16_t  ejeY;      // Eje Y recibido por el esclavo
  uint8_t  pulsador;  // Pulsador recibido por el esclavo
  int16_t  pulsoEsc;  // Pulso PWM aplicado al ESC (us)
  int8_t   dirSteer;  // Dirección aplicada (-1 izq, 0 centro, +1 der)
  uint8_t  pwmSteer;  // PWM aplicado a dirección (0..180)
  uint32_t timestamp; // Eco del timestamp del maestro para medir RTT (ms)
};

JoystickPacket datosJoystick;
volatile bool     hayDatosNuevos     = false;
volatile uint32_t ultimoPaqueteMs    = 0;
uint8_t           macMaestro[6]      = {0};
volatile bool     macMaestroConocida = false;
bool              maestroRegistrado  = false;

int      ultimoPulsoEsc   = NEUTRO;
int8_t   dirActual        = 0;     // -1 izquierda, 0 centro, +1 derecha
uint8_t  ultimoPwmSteer   = 0;
uint32_t tiempoInicioGiro = 0;
uint32_t ultimoLogMs      = 0;
bool     failsafeActivo   = false;

// ============================================================================
// 3. FUNCIONES DE ACTUACIÓN (ESC Y DIRECCIÓN)
// ============================================================================
void configurarESC() {
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcAttach(PIN_ESC, ESC_FREQ_HZ, ESC_RES_BITS);
#else
  ledcSetup(ESC_LEDC_CH, ESC_FREQ_HZ, ESC_RES_BITS);
  ledcAttachPin(PIN_ESC, ESC_LEDC_CH);
#endif
}

void fijarESC(int pulso_us) {
  pulso_us = constrain(pulso_us, 1000, 2000);
  uint32_t duty = (uint32_t)pulso_us * ((1UL << ESC_RES_BITS) - 1UL) / 20000UL;
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcWrite(PIN_ESC, duty);
#else
  ledcWrite(ESC_LEDC_CH, duty);
#endif
  ultimoPulsoEsc = pulso_us;
}

void actualizarESC(int pulso_us) {
  pulso_us = constrain(pulso_us, 1000, 2000);
  if (pulso_us != ultimoPulsoEsc) {
    fijarESC(pulso_us);
  }
}

void pararDireccion() {
  analogWrite(PIN_STEER_IN1, 0);
  analogWrite(PIN_STEER_IN2, 0);
}

void girarIzquierda(uint8_t pwm) {
  analogWrite(PIN_STEER_IN1, pwm);
  analogWrite(PIN_STEER_IN2, 0);
}

void girarDerecha(uint8_t pwm) {
  analogWrite(PIN_STEER_IN1, 0);
  analogWrite(PIN_STEER_IN2, pwm);
}

// ============================================================================
// 4. RECEPCIÓN ESP-NOW Y CONTROL EN TIEMPO REAL
// ============================================================================
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *incomingData, int len) {
  if (len == sizeof(JoystickPacket)) {
    memcpy(&datosJoystick, incomingData, sizeof(JoystickPacket));
    if (!macMaestroConocida && recv_info != nullptr) {
      memcpy(macMaestro, recv_info->src_addr, 6);
      macMaestroConocida = true;
    }
    ultimoPaqueteMs = millis();
    hayDatosNuevos  = true;
  }
}
#else
void onDataRecv(const uint8_t *mac_addr, const uint8_t *incomingData, int len) {
  if (len == sizeof(JoystickPacket)) {
    memcpy(&datosJoystick, incomingData, sizeof(JoystickPacket));
    if (!macMaestroConocida && mac_addr != nullptr) {
      memcpy(macMaestro, mac_addr, 6);
      macMaestroConocida = true;
    }
    ultimoPaqueteMs = millis();
    hayDatosNuevos  = true;
  }
}
#endif

void aplicarControlJoystick(const struct JoystickPacket &pkt) {
  // Parada de emergencia si se pulsa el botón del joystick
  if (pkt.pulsador == 1) {
    actualizarESC(NEUTRO);
    pararDireccion();
    dirActual        = 0;
    ultimoPwmSteer   = 0;
    tiempoInicioGiro = 0;
    return;
  }

  // 1. Tracción (Eje Y -> Pulso PWM 50 Hz para ESC LRP con rampa suave)
  int16_t y = constrain(pkt.ejeY, (int16_t)0, (int16_t)4095);
  if (y > (JOY_CENTRO + JOY_ZONA_MUERTA)) {
    int pulso = map(y, JOY_CENTRO + JOY_ZONA_MUERTA, 4095, 1520, ESC_MAX_ADELANTE);
    actualizarESC(pulso);
  } else if (y < (JOY_CENTRO - JOY_ZONA_MUERTA)) {
    int pulso = map(y, JOY_CENTRO - JOY_ZONA_MUERTA, 0, 1480, ESC_MAX_ATRAS);
    actualizarESC(pulso);
  } else {
    actualizarESC(NEUTRO);
  }

  // 2. Dirección (Eje X -> L298N con protección contra bloqueo mecánico en topes)
  int16_t x = constrain(pkt.ejeX, (int16_t)0, (int16_t)4095);
  int8_t  nuevaDir = 0;
  uint8_t pwmGiro  = 0;

  if (x < (JOY_CENTRO - JOY_ZONA_MUERTA)) {
    nuevaDir = -1;
    pwmGiro  = (uint8_t)map(x, JOY_CENTRO - JOY_ZONA_MUERTA, 0, 80, STEER_MAX_PWM);
  } else if (x > (JOY_CENTRO + JOY_ZONA_MUERTA)) {
    nuevaDir = 1;
    pwmGiro  = (uint8_t)map(x, JOY_CENTRO + JOY_ZONA_MUERTA, 4095, 80, STEER_MAX_PWM);
  }

  if (nuevaDir == 0) {
    pararDireccion();
    dirActual        = 0;
    ultimoPwmSteer   = 0;
    tiempoInicioGiro = 0;
  } else {
    if (nuevaDir != dirActual) {
      dirActual        = nuevaDir;
      tiempoInicioGiro = millis();
    }

    if (millis() - tiempoInicioGiro >= STEER_MAX_ON_TIME_MS) {
      // Corte por timeout para proteger motor DC y L298N en topes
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
}

// ============================================================================
// 5. SETUP Y LOOP PRINCIPAL (SIN BLOQUEOS)
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== CONTROL COCHE RC POR ESP-NOW (SIN SECUENCIA INICIAL) ===");

  // Configurar dirección en reposo seguro
  pinMode(PIN_STEER_IN1, OUTPUT);
  pinMode(PIN_STEER_IN2, OUTPUT);
  pararDireccion();

  // Configurar y armar el ESC LRP en neutro obligatorio (1500 us durante 2 s)
  configurarESC();
  fijarESC(NEUTRO);
  Serial.println("Armando ESC en neutro (1500 us, 2 s)...");
  delay(2000);

  // Inicializar WiFi en modo estación de baja latencia y ESP-NOW (Esclavo ESP-32D)
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false); // Desactiva ahorro de energía WiFi para respuesta inmediata
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);

  Serial.print("MAC Esclavo (ESP-32D): ");
  Serial.println(WiFi.macAddress());

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERROR] Fallo al inicializar ESP-NOW en Esclavo");
  } else {
    esp_now_register_recv_cb(onDataRecv);
    Serial.println("[OK] ESP-NOW Esclavo listo esperando ordenes del Joystick.");
  }
}

void loop() {
  const uint32_t ahora = millis();

  if (hayDatosNuevos) {
    hayDatosNuevos = false;
    failsafeActivo = false;
    JoystickPacket pkt = datosJoystick;
    aplicarControlJoystick(pkt);

    // Registrar MAC del Maestro tras el primer paquete y devolver eco inmediato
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
      eco.pulsador  = pkt.pulsador;
      eco.pulsoEsc  = (int16_t)ultimoPulsoEsc;
      eco.dirSteer  = dirActual;
      eco.pwmSteer  = ultimoPwmSteer;
      eco.timestamp = pkt.timestamp;
      esp_now_send(macMaestro, (const uint8_t *)&eco, sizeof(eco));
    }
  }

  // Failsafe por pérdida de señal ESP-NOW (> 300 ms sin paquetes)
  if ((ultimoPaqueteMs > 0) && (ahora - ultimoPaqueteMs > ESP_NOW_TIMEOUT_MS)) {
    if (!failsafeActivo) {
      failsafeActivo   = true;
      actualizarESC(NEUTRO);
      pararDireccion();
      dirActual        = 0;
      ultimoPwmSteer   = 0;
      tiempoInicioGiro = 0;
      Serial.println("[WARN] Failsafe ESP-NOW: sin senal -> neutro y direccion parada.");
    }
  }

  // Depuración no bloqueante cada 500 ms
  if (ahora - ultimoLogMs >= 500) {
    ultimoLogMs = ahora;
    if (ultimoPaqueteMs > 0) {
      Serial.print("RX X: ");
      Serial.print(datosJoystick.ejeX);
      Serial.print("\tY: ");
      Serial.print(datosJoystick.ejeY);
      Serial.print("\tBtn: ");
      Serial.print(datosJoystick.pulsador);
      Serial.print("\t| ESC us: ");
      Serial.println(ultimoPulsoEsc);
    }
  }
}
