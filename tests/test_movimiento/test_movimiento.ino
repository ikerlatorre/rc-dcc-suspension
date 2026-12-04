/*
 * Prueba rápida y sencilla de movimiento (Ruedas en el aire)
 * Adaptada a la instalación física del Nodo 1 (ESP32-DevKitC 38 pines):
 *   - ESC LRP AI Runner Reverse V2.09 (Tracción): GPIO 18 (cable Blanco)
 *       * Rojo  -> 5V del ESP32 (SOLO sin USB conectado; desconectar si usas USB)
 *       * Negro -> GND común del ESP32
 *   - L298N (Dirección con jumper ENA puesto, solo 2 señales):
 *       * IN1 -> GPIO 26 (giro izquierda por PWM directo)
 *       * IN2 -> GPIO 27 (giro derecha por PWM directo)
 *       * Jumper ENA colocado en el L298N (no se usa GPIO 25)
 *
 * ADVERTENCIA DE SEGURIDAD:
 *   - Coloca el coche con las RUEDAS EN EL AIRE antes de encender la batería.
 *   - NUNCA conectes los 9.6 V de la batería directamente al ESP32.
 *   - Une todas las masas (GND batería 9.6 V, cable Negro ESC, GND L298N y GND ESP32).
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>

// 1. Pines de nuestra instalación
#define PIN_ESC       18  // Cable BLANCO del ESC LRP (PWM hardware 50 Hz)
#define PIN_STEER_IN1 26  // Entrada IN1 del puente H L298N (Izquierda)
#define PIN_STEER_IN2 27  // Entrada IN2 del puente H L298N (Derecha)

// 2. Configuración PWM hardware (LEDC) del ESC LRP (50 Hz continuos)
#define ESC_FREQ_HZ   50
#define ESC_RES_BITS  14  // Resolución de 14 bits (0..16383)
#define ESC_LEDC_CH   6   // Canal 6 (Timer 3 en core 2.x; evita colisión con analogWrite)

// 3. Velocidades del coche (en microsegundos, rango 1000-2000 us)
#define NEUTRO        1500  // Coche quieto / armado obligatorio
#define ADELANTE      1620  // Avance suave
#define FRENO         1350  // Primer toque atrás: activa freno y desbloquea reversa
#define ATRAS         1250  // Segundo toque atrás: marcha atrás suave (supera zona muerta)

// 4. Fuerza y tiempo de giro (protegido para no forzar topes mecánicos)
#define FUERZA_GIRO   160   // De 0 a 255 (< 200 límite seguro en IN1/IN2)
#define TIEMPO_GIRO   350   // Milisegundos (< 600 ms límite máximo continuo)

// Configura el periférico LEDC para enviar pulsos continuos de 50 Hz al ESC
void configurarESC() {
  ledcAttach(PIN_ESC, ESC_FREQ_HZ, ESC_RES_BITS);
  Serial.println("\n=== Version 3 ===");

}

// Actualiza el ancho de pulso del ESC (1000-2000 us) mantenido de forma continua
void fijarESC(int pulso_us) {
  pulso_us = constrain(pulso_us, 1000, 2000);
  uint32_t duty = (uint32_t)pulso_us * ((1UL << ESC_RES_BITS) - 1UL) / 20000UL;
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcWrite(PIN_ESC, duty);
#else
  ledcWrite(ESC_LEDC_CH, duty);
#endif
}

// Control de dirección por 2 pines con PWM directo (siempre analogWrite en ambos)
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
// ESCLAVO ESP-NOW (ESP-32D) Y ADAPTACIÓN DE DATOS JOYSTICK -> PWM
// ============================================================================
#define JOY_CENTRO           2048  // Centro teórico ADC 12 bits (0..4095)
#define JOY_ZONA_MUERTA      300   // Banda muerta alrededor del centro
#define ESC_MAX_ADELANTE     1800  // Límite seguro avance (us)
#define ESC_MAX_ATRAS        1200  // Límite seguro marcha atrás (us)
#define STEER_MAX_PWM        180   // Límite de PWM (< 200) para proteger motor DC
#define STEER_MAX_ON_TIME_MS 600   // Timeout continuo en tope mecánico (ms)
#define ESP_NOW_TIMEOUT_MS   500   // Failsafe: corta si no llegan datos en 500 ms

// Trama ESP-NOW compartida entre Maestro (Joystick) y Esclavo (Coche RC)
struct __attribute__((packed)) JoystickPacket {
  int16_t  ejeX;      // Valor analógico eje X (0..4095)
  int16_t  ejeY;      // Valor analógico eje Y (0..4095)
  uint8_t  pulsador;  // Estado del pulsador (1 = pulsado, 0 = suelto)
  uint32_t timestamp; // Marca de tiempo del maestro en milisegundos
};

JoystickPacket datosJoystick;
volatile bool     hayDatosNuevos  = false;
volatile uint32_t ultimoPaqueteMs = 0;

int8_t   dirActual        = 0;     // -1 izquierda, 0 centro, +1 derecha
uint32_t tiempoInicioGiro = 0;

#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *incomingData, int len) {
  (void)recv_info;
#else
void onDataRecv(const uint8_t *mac_addr, const uint8_t *incomingData, int len) {
  (void)mac_addr;
#endif
  if (len == sizeof(JoystickPacket)) {
    memcpy(&datosJoystick, incomingData, sizeof(JoystickPacket));
    ultimoPaqueteMs = millis();
    hayDatosNuevos  = true;
  }
}

void aplicarControlJoystick(const struct JoystickPacket &pkt) {
  // Parada de emergencia si se pulsa el botón del joystick
  if (pkt.pulsador == 1) {
    fijarESC(NEUTRO);
    pararDireccion();
    dirActual        = 0;
    tiempoInicioGiro = 0;
    return;
  }

  // 1. Tracción (Eje Y -> Pulso PWM 50 Hz para ESC LRP)
  int16_t y = constrain(pkt.ejeY, (int16_t)0, (int16_t)4095);
  if (y > (JOY_CENTRO + JOY_ZONA_MUERTA)) {
    int pulso = map(y, JOY_CENTRO + JOY_ZONA_MUERTA, 4095, 1550, ESC_MAX_ADELANTE);
    fijarESC(pulso);
  } else if (y < (JOY_CENTRO - JOY_ZONA_MUERTA)) {
    int pulso = map(y, JOY_CENTRO - JOY_ZONA_MUERTA, 0, 1450, ESC_MAX_ATRAS);
    fijarESC(pulso);
  } else {
    fijarESC(NEUTRO);
  }

  // 2. Dirección (Eje X -> L298N con protección contra bloqueo mecánico en topes)
  int16_t x = constrain(pkt.ejeX, (int16_t)0, (int16_t)4095);
  int8_t nuevaDir = 0;
  uint8_t pwmGiro = 0;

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
    tiempoInicioGiro = 0;
  } else {
    if (nuevaDir != dirActual) {
      dirActual        = nuevaDir;
      tiempoInicioGiro = millis();
    }

    if (millis() - tiempoInicioGiro >= STEER_MAX_ON_TIME_MS) {
      // Corte por timeout para evitar sobrecalentamiento/bloqueo en topes
      pararDireccion();
    } else if (nuevaDir < 0) {
      girarIzquierda(pwmGiro);
    } else {
      girarDerecha(pwmGiro);
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== INICIANDO PRUEBA DEL COCHE (RUEDAS EN EL AIRE) ===");

  // Configurar dirección en reposo seguro
  pinMode(PIN_STEER_IN1, OUTPUT);
  pinMode(PIN_STEER_IN2, OUTPUT);
  pararDireccion();

  // Configurar PWM hardware continuo del ESC e inicializar en neutro
  configurarESC();
  fijarESC(NEUTRO);

  // PASO 1: Armar el ESC (2.5 segundos en neutro continuo a 50 Hz)
  Serial.println("1. Armando ESC en neutro (1500 us, 2.5 s)...");
  delay(2500);

  // PASO 2: Girar a la izquierda (el ESC sigue recibiendo 1500 us por hardware)
  Serial.println("2. Girando IZQUIERDA...");
  girarIzquierda(FUERZA_GIRO);
  delay(TIEMPO_GIRO);
  pararDireccion();
  delay(500);

  // PASO 3: Girar a la derecha
  Serial.println("3. Girando DERECHA...");
  girarDerecha(FUERZA_GIRO);
  delay(TIEMPO_GIRO);
  pararDireccion();
  delay(500);

  // PASO 4: Avanzar 1 segundo y volver a neutro
  Serial.println("4. Avanzando suave...");
  fijarESC(ADELANTE);
  delay(1000);
  fijarESC(NEUTRO);
  delay(1000);

  // PASO 5: Marcha atrás con doble toque (Freno -> Neutro -> Reversa)
  Serial.println("5. Marcha atras suave (doble toque LRP: freno -> neutro -> atras)...");
  fijarESC(FRENO);    // Primer toque atrás: frena y arma la marcha atrás
  delay(350);
  fijarESC(NEUTRO);   // Pausa obligatoria en neutro
  delay(350);
  fijarESC(ATRAS);    // Segundo toque atrás: ahora sí gira en reversa
  delay(2000);
  fijarESC(NEUTRO);   // Volver a neutro
  delay(1000);

  Serial.println("=== PRUEBA TERMINADA (ESC en neutro seguro, direccion parada) ===");

  // Inicialización de WiFi en modo estación y ESP-NOW (Esclavo ESP-32D)
  WiFi.mode(WIFI_STA);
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
  // Reposo seguro; LEDC sigue enviando 1500 us a 50 Hz al ESC.
  // Pulsa el botón EN/RST del ESP32 para repetir la prueba.
  // delay(1000); // Comentado para procesar telemetría ESP-NOW en tiempo real sin bloquear

  if (hayDatosNuevos) {
    hayDatosNuevos = false;
    JoystickPacket pkt = datosJoystick;
    aplicarControlJoystick(pkt);
  }

  // Failsafe por pérdida de señal ESP-NOW
  if ((ultimoPaqueteMs > 0) && (millis() - ultimoPaqueteMs > ESP_NOW_TIMEOUT_MS)) {
    fijarESC(NEUTRO);
    pararDireccion();
    dirActual        = 0;
    tiempoInicioGiro = 0;
  }
}
