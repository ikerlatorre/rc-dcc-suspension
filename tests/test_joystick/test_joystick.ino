/*
   Prácticas de Arduino. Departamento de Ingeniería Eléctrica. Escuela de Ingeniería de Vitoria-Gasteiz.
   Programa que envía al Monitor Serie los valores X e Y de un Joystick Analógico. 
   Los ejes van desde 0 a 1023.
*/

#include <WiFi.h>
#include <esp_now.h>

// Inicializamos variables
int pinPulsador = 33;  // El pulsador está conectado al pin 2
int xPin = 32;        // Entrada analógica A0 para lectura del eje X
int yPin = 25;        // Entrada analógica A1 para lectura del eje Y // ADVERTENCIA: GPIO 25 es ADC2 en ESP-WROOM-32 y puede fallar al usar WiFi/ESP-NOW; si pasa, mover el cable a GPIO 34 o 35 (ADC1)

int valPulsador = 0;  // Variable de lectura del pulsador
int valEjeX = 0;     // Variable de lectura del eje X
int valEjeY = 0;     // Variable de lectura del eje Y
int angX = 0;
int angY = 0;

// Configuración Maestro ESP-NOW (ESP-WROOM-32)
// Broadcast por defecto para prueba inmediata; puedes sustituir por la MAC del ESP-32D esclavo
uint8_t macEsclavo[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// Trama ESP-NOW compartida entre Maestro (Joystick) y Esclavo (Coche RC)
typedef struct __attribute__((packed)) {
  int16_t  ejeX;      // Valor analógico eje X (0..4095)
  int16_t  ejeY;      // Valor analógico eje Y (0..4095)
  uint8_t  pulsador;  // Estado del pulsador (1 = pulsado, 0 = suelto)
  uint32_t timestamp; // Marca de tiempo del maestro en milisegundos
} JoystickPacket;

JoystickPacket datosSalida;
uint32_t ultimoEnvioMs = 0;
uint32_t ultimoLogMs   = 0;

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

void setup() {
  Serial.begin (115200);                  // Inicializacion de la comunicacion serie a 9600 bps
  pinMode(pinPulsador, INPUT_PULLUP);   // El pulsador como entrada
  //digitalWrite(pinPulsador, HIGH);

  // Inicialización de WiFi en modo estación y ESP-NOW (Maestro)
  WiFi.mode(WIFI_STA);
  Serial.print("MAC Maestro (ESP-WROOM-32): ");
  Serial.println(WiFi.macAddress());

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERROR] Fallo al inicializar ESP-NOW en Maestro");
  } else {
    esp_now_register_send_cb(onDataSent);

    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, macEsclavo, 6);
    peerInfo.channel = 0;
    peerInfo.encrypt = false;

    if (esp_now_add_peer(&peerInfo) != ESP_OK) {
      Serial.println("[ERROR] No se pudo registrar el peer Esclavo");
    } else {
      Serial.println("[OK] ESP-NOW Maestro listo enviando señal digital.");
    }
  }
}

void loop() {
  valEjeX = analogRead(xPin);           // Lectura del puerto analógico A0 del eje X
  valEjeY = analogRead(yPin);           // Lectura del puerto analógico A1 del eje Y
  valPulsador = digitalRead(pinPulsador); // Lectura del pulsador

  uint32_t ahora = millis();

  // Envío digital continuo por ESP-NOW cada 50 ms (20 Hz)
  if (ahora - ultimoEnvioMs >= 50) {
    ultimoEnvioMs = ahora;

    datosSalida.ejeX      = (int16_t)valEjeX;
    datosSalida.ejeY      = (int16_t)valEjeY;
    datosSalida.pulsador  = (uint8_t)(!valPulsador);
    datosSalida.timestamp = ahora;

    esp_now_send(macEsclavo, (const uint8_t *)&datosSalida, sizeof(datosSalida));
  }

  if (ahora - ultimoLogMs >= 500) {
    ultimoLogMs = ahora;
    Serial.print("Eje X: ");
    Serial.print(valEjeX);  // Muestra  los valores del Eje X de 0 a 1023
    Serial.print("\t");     //Sirve para generar un espacio entre dos palabras, sangría
    Serial.print("Eje Y: ");
    Serial.print(valEjeY);  // Muestra  los valores del Eje Y de 0 a 1023
    Serial.print("\t");

    Serial.print("Pulsador:  ");
    Serial.print(!valPulsador);
    Serial.print("\n");
  }
  // delay(500);               // Se añade un retraso entre lecturas (comentado para no bloquear envío ESP-NOW a 20 Hz)

}
