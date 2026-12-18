/*
 * Prácticas de Arduino. Departamento de Ingeniería Eléctrica. Escuela de Ingeniería de Vitoria-Gasteiz.
 * Programa Maestro ESP-NOW (ESP-WROOM-32) que lee dos joysticks analógicos independientes:
 *   - Joystick 1 (GPIO 35, ADC1): Eje X (dirección)
 *   - Joystick 2 (GPIO 34, ADC1): Eje Y (acelerador / freno)
 * Los valores calibrados y centrados en 0 se envían instantáneamente en el rango -512..512.
 * También recibe tramas de eco del Esclavo (Coche RC) para monitorización y medida de latencia (RTT).
 */

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ============================================================================
// 1. PINES Y CONFIGURACIÓN ESP-NOW
// ============================================================================
#define ESPNOW_CHANNEL 1  // Canal WiFi fijo sincronizado con el Esclavo

int xPin = 35;            // Joystick 1: Entrada analógica ADC1_CH7 (GPIO 35) para el eje X (Dirección)
int yPin = 34;            // Joystick 2: Entrada analógica ADC1_CH6 (GPIO 34) para el eje Y (Tracción)

int valEjeX = 0;          // Lectura cruda instantánea del eje X (0..4095)
int valEjeY = 0;          // Lectura cruda instantánea del eje Y (0..4095)

// Dirección MAC del Esclavo (Broadcast por defecto; sustituible por la MAC real del ESP-32D)
uint8_t macEsclavo[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ============================================================================
// 2. TRAMAS DE COMUNICACIÓN ESP-NOW (SINCRONIZADAS CON EL ESCLAVO)
// ============================================================================
// Trama enviada desde el Maestro (Joysticks) hacia el Esclavo (Coche RC)
struct __attribute__((packed)) JoystickPacket {
  int16_t  ejeX;      // Valor mapeado eje X (-512..512, centro en 0)
  int16_t  ejeY;      // Valor mapeado eje Y (-512..512, centro en 0)
  uint32_t timestamp; // Marca de tiempo del maestro en milisegundos
};

// Trama de eco devuelta por el Esclavo para verificar en el Monitor Serie del Maestro
struct __attribute__((packed)) SlaveEchoPacket {
  int16_t  ejeX;      // Eje X recibido por el esclavo (-512..512)
  int16_t  ejeY;      // Eje Y recibido por el esclavo (-512..512)
  int16_t  pulsoEsc;  // Pulso PWM aplicado al ESC (us)
  int8_t   dirSteer;  // Dirección aplicada (-1 izq, 0 centro, +1 der)
  uint8_t  pwmSteer;  // PWM aplicado a ENA del L298N (0..180)
  uint32_t timestamp; // Eco del timestamp del maestro para medir RTT (ms)
};

// Variables de estado de comunicación y temporización
JoystickPacket  datosSalida;
SlaveEchoPacket ecoEsclavo;
uint8_t           macEsclavoReal[6]   = {0};
volatile bool     macEsclavoConocida  = false;
bool              esclavoUnicastListo = false;
volatile bool     hayEcoNuevo         = false;
bool              ecoRecibidoAlgunaVez = false;
volatile uint32_t ultimoRttMs         = 0;

uint32_t ultimoEnvioMs = 0;
uint32_t ultimoLogMs   = 0;
portMUX_TYPE muxEco    = portMUX_INITIALIZER_UNLOCKED;

// ============================================================================
// 3. CALIBRACIÓN, FILTRADO Y MAPEO DE EJES (-512 A 512, CENTRO EN 0)
// ============================================================================
#define ZONA_MUERTA_JOY 220 // Banda muerta en cuentas ADC (~10 %) para evitar vibración/bloqueo en reposo
int centroX = 2048;         // Centro calibrado del Joystick 1 (Eje X)
int centroY = 2048;         // Centro calibrado del Joystick 2 (Eje Y)

// Lee 5 muestras rápidas y devuelve la mediana para eliminar picos espurios del ADC sin latencia
int leerMedianaADC(int pin) {
  int muestras[5];
  for (int i = 0; i < 5; i++) {
    muestras[i] = analogRead(pin);
    delayMicroseconds(30);
  }
  for (int i = 0; i < 4; i++) {
    for (int j = i + 1; j < 5; j++) {
      if (muestras[j] < muestras[i]) {
        int tmp = muestras[i];
        muestras[i] = muestras[j];
        muestras[j] = tmp;
      }
    }
  }
  return muestras[2];
}

// Centra un eje en 0 aplicando zona muerta y mapea al rango [-512, 512]
int centrarEje(int valor, int centro) {
  if (abs(valor - centro) <= ZONA_MUERTA_JOY) {
    return 0;
  }
  if (valor > centro + ZONA_MUERTA_JOY) {
    return constrain(map(valor, centro + ZONA_MUERTA_JOY, 4095, 0, 512), 0, 512);
  }
  return constrain(map(valor, 0, centro - ZONA_MUERTA_JOY, -512, 0), -512, 0);
}

// Promedia 20 lecturas filtradas en reposo al arrancar para fijar el punto neutro real de ambos joysticks
void calibrarCentroJoystick() {
  Serial.println("[CALIBRACION] No toques los joysticks...");
  long sumaX = 0;
  long sumaY = 0;
  int validasX = 0;
  int validasY = 0;

  for (int i = 0; i < 20; i++) {
    int lx = leerMedianaADC(xPin);
    int ly = leerMedianaADC(yPin);
    if (lx > 50 && lx < 4045) {
      sumaX += lx;
      validasX++;
    }
    if (ly > 50 && ly < 4045) {
      sumaY += ly;
      validasY++;
    }
    delay(10);
  }

  if (validasX > 0) {
    int promX = (int)(sumaX / validasX);
    if (promX >= 500 && promX <= 3600) {
      centroX = promX;
    }
  }
  if (validasY > 0) {
    int promY = (int)(sumaY / validasY);
    if (promY >= 500 && promY <= 3600) {
      centroY = promY;
    }
  }

  Serial.print("[CALIBRACION OK] Centro X: ");
  Serial.print(centroX);
  Serial.print(" | Centro Y: ");
  Serial.println(centroY);
}

// ============================================================================
// 4. CALLBACKS ESP-NOW
// ============================================================================
// Callback ejecutado tras cada intento de envío ESP-NOW
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 3, 0)
void onDataSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status) {
  (void)tx_info;
  (void)status;
}
#else
void onDataSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
  (void)mac_addr;
  (void)status;
}
#endif

// Callback ejecutado al recibir la trama de eco desde el Esclavo
#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *incomingData, int len) {
  if (len == sizeof(SlaveEchoPacket)) {
    portENTER_CRITICAL_ISR(&muxEco);
    memcpy(&ecoEsclavo, incomingData, sizeof(SlaveEchoPacket));
    if (!esclavoUnicastListo && recv_info != nullptr) {
      memcpy(macEsclavoReal, recv_info->src_addr, 6);
      macEsclavoConocida = true;
    }
    ultimoRttMs = millis() - ecoEsclavo.timestamp;
    hayEcoNuevo = true;
    portEXIT_CRITICAL_ISR(&muxEco);
  }
}
#else
void onDataRecv(const uint8_t *mac_addr, const uint8_t *incomingData, int len) {
  if (len == sizeof(SlaveEchoPacket)) {
    portENTER_CRITICAL_ISR(&muxEco);
    memcpy(&ecoEsclavo, incomingData, sizeof(SlaveEchoPacket));
    if (!esclavoUnicastListo && mac_addr != nullptr) {
      memcpy(macEsclavoReal, mac_addr, 6);
      macEsclavoConocida = true;
    }
    ultimoRttMs = millis() - ecoEsclavo.timestamp;
    hayEcoNuevo = true;
    portEXIT_CRITICAL_ISR(&muxEco);
  }
}
#endif

// ============================================================================
// 5. CONFIGURACIÓN INICIAL (SETUP)
// ============================================================================
void setup() {
  Serial.begin(115200); // Inicialización de la comunicación serie a 115200 bps

  // Inicialización de WiFi en modo estación (sin ahorro energético) y ESP-NOW (Maestro)
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false); // Desactiva ahorro de energía WiFi para mínima latencia
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  Serial.print("MAC Maestro (ESP-WROOM-32): ");
  Serial.println(WiFi.macAddress());

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERROR] Fallo al inicializar ESP-NOW en Maestro");
  } else {
    esp_now_register_send_cb(onDataSent);
    esp_now_register_recv_cb(onDataRecv);

    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, macEsclavo, 6);
    peerInfo.channel = ESPNOW_CHANNEL;
    peerInfo.encrypt = false;

    if (esp_now_add_peer(&peerInfo) != ESP_OK) {
      Serial.println("[ERROR] No se pudo registrar el peer Esclavo");
    } else {
      Serial.println("[OK] ESP-NOW Maestro listo enviando señal digital.");
    }
  }

  calibrarCentroJoystick();
}

// ============================================================================
// 6. BUCLE PRINCIPAL (LECTURA INSTANTÁNEA, ENVÍO Y MONITOR SERIE)
// ============================================================================
void loop() {
  uint32_t ahora = millis();

  // Procesa la bandera de nuevo eco recibido desde el Esclavo
  if (hayEcoNuevo) {
    hayEcoNuevo          = false;
    ecoRecibidoAlgunaVez = true;
  }

  // Registro automático en Unicast tras recibir el primer eco del esclavo (mínima latencia)
  if (macEsclavoConocida && !esclavoUnicastListo) {
    if (!esp_now_is_peer_exist(macEsclavoReal)) {
      esp_now_peer_info_t peerUnicast = {};
      memcpy(peerUnicast.peer_addr, macEsclavoReal, 6);
      peerUnicast.channel = ESPNOW_CHANNEL;
      peerUnicast.encrypt = false;
      if (esp_now_add_peer(&peerUnicast) == ESP_OK) {
        esclavoUnicastListo = true;
      }
    } else {
      esclavoUnicastListo = true;
    }
  }

  // Lectura filtrada por mediana rápida y envío continuo ESP-NOW cada 10 ms (100 Hz)
  if (ahora - ultimoEnvioMs >= 10) {
    ultimoEnvioMs = ahora;

    valEjeX = leerMedianaADC(xPin); // Lectura filtrada eje X (GPIO 35 -> Dirección)
    valEjeY = leerMedianaADC(yPin); // Lectura filtrada eje Y (GPIO 34 -> Motor)

    datosSalida.ejeX      = (int16_t)centrarEje(valEjeX, centroX);
    datosSalida.ejeY      = (int16_t)centrarEje(valEjeY, centroY);
    datosSalida.timestamp = ahora;

    const uint8_t *destino = esclavoUnicastListo ? macEsclavoReal : macEsclavo;
    esp_now_send(destino, (const uint8_t *)&datosSalida, sizeof(datosSalida));
  }

  // Impresión periódica por Monitor Serie cada 200 ms (crudos, enviados y eco completo del esclavo)
  if (ahora - ultimoLogMs >= 200) {
    ultimoLogMs = ahora;
    Serial.print("RAW X(35):");
    Serial.print(valEjeX);
    Serial.print(" Y(34):");
    Serial.print(valEjeY);
    Serial.print(" | TX X:");
    Serial.print(datosSalida.ejeX); // Valor enviado (-512..512)
    Serial.print(" Y:");
    Serial.print(datosSalida.ejeY); // Valor enviado (-512..512)

    if (ecoRecibidoAlgunaVez) {
      SlaveEchoPacket ecoCopia;
      uint32_t rttCopia;
      portENTER_CRITICAL(&muxEco);
      ecoCopia = ecoEsclavo;
      rttCopia = ultimoRttMs;
      portEXIT_CRITICAL(&muxEco);

      Serial.print(" | ECO RX X:");
      Serial.print(ecoCopia.ejeX);
      Serial.print(" Y:");
      Serial.print(ecoCopia.ejeY);
      Serial.print(" ESC:");
      Serial.print(ecoCopia.pulsoEsc);
      Serial.print("us Dir:");
      Serial.print(ecoCopia.dirSteer);
      Serial.print("(");
      Serial.print(ecoCopia.pwmSteer);
      Serial.print(") RTT:");
      Serial.print(rttCopia);
      Serial.println("ms");
    } else {
      Serial.println(" | ECO: --");
    }
  }
}
