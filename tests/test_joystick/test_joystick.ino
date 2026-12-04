/*
   Prácticas de Arduino. Departamento de Ingeniería Eléctrica. Escuela de Ingeniería de Vitoria-Gasteiz.
   Programa que envía al Monitor Serie los valores X e Y de un Joystick Analógico. 
   Los ejes van desde 0 a 1023.
*/

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define ESPNOW_CHANNEL 1

// Inicializamos variables
int pinPulsador = 33;  // El pulsador está conectado al pin 2
int xPin = 32;        // Entrada analógica A0 para lectura del eje X
int yPin = 35;        // Entrada analógica A1 para lectura del eje Y // ADVERTENCIA: GPIO 25 es ADC2 en ESP-WROOM-32 y puede fallar al usar WiFi/ESP-NOW; si pasa, mover el cable a GPIO 34 o 35 (ADC1)

int valPulsador = 0;  // Variable de lectura del pulsador
int valEjeX = 0;     // Variable de lectura del eje X
int valEjeY = 0;     // Variable de lectura del eje Y
int angX = 0;
int angY = 0;

// Configuración Maestro ESP-NOW (ESP-WROOM-32)
// Broadcast por defecto para prueba inmediata; puedes sustituir por la MAC del ESP-32D esclavo
uint8_t macEsclavo[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// Trama ESP-NOW compartida entre Maestro (Joystick) y Esclavo (Coche RC)
struct __attribute__((packed)) JoystickPacket {
  int16_t  ejeX;      // Valor analógico eje X (0..4095)
  int16_t  ejeY;      // Valor analógico eje Y (0..4095)
  uint8_t  pulsador;  // Estado del pulsador (1 = pulsado, 0 = suelto)
  uint32_t timestamp; // Marca de tiempo del maestro en milisegundos
};

// Trama de eco devuelta por el Esclavo para verificar en el Monitor Serie del Maestro
struct __attribute__((packed)) SlaveEchoPacket {
  int16_t  ejeX;      // Eje X recibido por el esclavo
  int16_t  ejeY;      // Eje Y recibido por el esclavo
  uint8_t  pulsador;  // Pulsador recibido por el esclavo
  int16_t  pulsoEsc;  // Pulso PWM aplicado al ESC (us)
  int8_t   dirSteer;  // Dirección aplicada (-1 izq, 0 centro, +1 der)
  uint8_t  pwmSteer;  // PWM aplicado a dirección (0..180)
  uint32_t timestamp; // Eco del timestamp del maestro para medir RTT (ms)
};

JoystickPacket  datosSalida;
SlaveEchoPacket ecoEsclavo;
uint8_t  macEsclavoReal[6]     = {0};
volatile bool macEsclavoConocida = false;
bool     esclavoUnicastListo   = false;
volatile bool hayEcoNuevo      = false;
bool     ecoRecibidoAlgunaVez  = false;
volatile uint32_t ultimoRttMs  = 0;

uint32_t ultimoMuestreoMs = 0;
uint32_t ultimoEnvioMs    = 0;
uint32_t ultimoLogMs      = 0;

#define ZONA_MUERTA_JOY 450 // Zona muerta ampliada para reducir sensibilidad (subir/bajar según preferencia)
int centroX = 2048;
int centroY = 2048;
int histX[3] = {2048, 2048, 2048};
int histY[3] = {2048, 2048, 2048};
uint8_t idxHist = 0;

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

int mediana3(int a, int b, int c) {
  if ((a <= b && b <= c) || (c <= b && b <= a)) return b;
  if ((b <= a && a <= c) || (c <= a && a <= b)) return a;
  return c;
}

int centrarEje(int valor, int centro) {
  if (abs(valor - centro) <= ZONA_MUERTA_JOY) {
    return 2048;
  }
  if (valor > centro + ZONA_MUERTA_JOY) {
    return constrain(map(valor, centro + ZONA_MUERTA_JOY, 4095, 2048, 4095), 2048, 4095);
  }
  return constrain(map(valor, 0, centro - ZONA_MUERTA_JOY, 0, 2048), 0, 2048);
}

void calibrarCentroJoystick() {
  Serial.println("[CALIBRACION] No toques el joystick...");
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

  for (int i = 0; i < 3; i++) {
    histX[i] = centroX;
    histY[i] = centroY;
  }

  Serial.print("[CALIBRACION OK] Centro X: ");
  Serial.print(centroX);
  Serial.print(" | Centro Y: ");
  Serial.println(centroY);
}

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

#if defined(ESP_ARDUINO_VERSION) && ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *incomingData, int len) {
  if (len == sizeof(SlaveEchoPacket)) {
    memcpy(&ecoEsclavo, incomingData, sizeof(SlaveEchoPacket));
    if (!esclavoUnicastListo && recv_info != nullptr) {
      memcpy(macEsclavoReal, recv_info->src_addr, 6);
      macEsclavoConocida = true;
    }
    ultimoRttMs = millis() - ecoEsclavo.timestamp;
    hayEcoNuevo = true;
  }
}
#else
void onDataRecv(const uint8_t *mac_addr, const uint8_t *incomingData, int len) {
  if (len == sizeof(SlaveEchoPacket)) {
    memcpy(&ecoEsclavo, incomingData, sizeof(SlaveEchoPacket));
    if (!esclavoUnicastListo && mac_addr != nullptr) {
      memcpy(macEsclavoReal, mac_addr, 6);
      macEsclavoConocida = true;
    }
    ultimoRttMs = millis() - ecoEsclavo.timestamp;
    hayEcoNuevo = true;
  }
}
#endif

void setup() {
  Serial.begin (115200);                  // Inicializacion de la comunicacion serie a 9600 bps
  pinMode(pinPulsador, INPUT_PULLUP);   // El pulsador como entrada
  //digitalWrite(pinPulsador, HIGH);

  // Inicialización de WiFi en modo estación y ESP-NOW (Maestro)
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

void loop() {
  // valEjeX = analogRead(xPin);           // Lectura del puerto analógico A0 del eje X (comentado para no saturar ADC/WiFi en cada ciclo)
  // valEjeY = analogRead(yPin);           // Lectura del puerto analógico A1 del eje Y (comentado para no saturar ADC/WiFi en cada ciclo)
  // valPulsador = digitalRead(pinPulsador); // Lectura del pulsador

  uint32_t ahora = millis();

  if (hayEcoNuevo) {
    hayEcoNuevo         = false;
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

  // Lectura directa + envío ESP-NOW a 100 Hz (10 ms) sin retardo multiciclo de mediana3
  // if (ahora - ultimoMuestreoMs >= 10) { ... } // Integrado en ciclo único de 10 ms para mínima latencia
  if (ahora - ultimoEnvioMs >= 10) {
    ultimoEnvioMs    = ahora;
    ultimoMuestreoMs = ahora;

    valEjeX     = leerMedianaADC(xPin);
    valEjeY     = leerMedianaADC(yPin);
    valPulsador = digitalRead(pinPulsador);

    // int xLimpio = mediana3(histX[0], histX[1], histX[2]); // Sin retardo multiciclo
    // int yLimpio = mediana3(histY[0], histY[1], histY[2]);
    datosSalida.ejeX      = (int16_t)centrarEje(valEjeX, centroX);
    datosSalida.ejeY      = (int16_t)centrarEje(valEjeY, centroY);
    datosSalida.pulsador  = (uint8_t)(!valPulsador);
    datosSalida.timestamp = ahora;

    const uint8_t *destino = esclavoUnicastListo ? macEsclavoReal : macEsclavo;
    esp_now_send(destino, (const uint8_t *)&datosSalida, sizeof(datosSalida));
  }

  // if (ahora - ultimoLogMs >= 500) {
  if (ahora - ultimoLogMs >= 200) {
    ultimoLogMs = ahora;
    Serial.print("Eje X: ");
    Serial.print(valEjeX);  // Muestra  los valores del Eje X de 0 a 1023
    Serial.print("\t");     //Sirve para generar un espacio entre dos palabras, sangría
    Serial.print("Eje Y: ");
    Serial.print(valEjeY);  // Muestra  los valores del Eje Y de 0 a 1023
    Serial.print("\t");

    Serial.print("Pulsador:  ");
    Serial.print(!valPulsador);
    Serial.print("\t| Enviado X: ");
    Serial.print(datosSalida.ejeX);
    Serial.print("\tY: ");
    Serial.print(datosSalida.ejeY);

    if (ecoRecibidoAlgunaVez) {
      Serial.print("\t| ECO Esclavo X:");
      Serial.print(ecoEsclavo.ejeX);
      Serial.print(" Y:");
      Serial.print(ecoEsclavo.ejeY);
      Serial.print(" Btn:");
      Serial.print(ecoEsclavo.pulsador);
      Serial.print(" ESC:");
      Serial.print(ecoEsclavo.pulsoEsc);
      Serial.print("us Dir:");
      Serial.print(ecoEsclavo.dirSteer);
      Serial.print("(");
      Serial.print(ecoEsclavo.pwmSteer);
      Serial.print(") RTT:");
      Serial.print(ultimoRttMs);
      Serial.print("ms");
    } else {
      Serial.print("\t| ECO Esclavo: esperando...");
    }
    Serial.print("\n");
  }
  // delay(500);               // Se añade un retraso entre lecturas (comentado para no bloquear envío ESP-NOW a 20 Hz)

}
