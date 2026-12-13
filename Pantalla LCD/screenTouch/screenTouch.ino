   //////////////////////////////////////////////
  //        2.8" TOUCH SCREEN DEMO            //
 //                                          //
//           http://www.educ8s.tv           //
/////////////////////////////////////////////

#include <Adafruit_TFTLCD.h>
#include <Adafruit_GFX.h>
#include <TouchScreen.h>
#include <Wire.h>

#define LCD_CS A3
#define LCD_CD A2
#define LCD_WR A1
#define LCD_RD A0
#define LCD_RESET A4

#define TS_MINX 204
#define TS_MINY 195
#define TS_MAXX 948
#define TS_MAXY 910

#define YP A2  // must be an analog pin, use "An" notation!
#define XM A3  // must be an analog pin, use "An" notation!
#define YM 8   // can be a digital pin
#define XP 9   // can be a digital pin

#define BLACK   0x0000
#define BLUE    0x001F
#define RED     0xF800
#define GREEN   0x07E0
#define CYAN    0x07FF
#define MAGENTA 0xF81F
#define YELLOW  0xFFE0
#define WHITE   0xFFFF

// --- Configuracion del sensor GY-521 (MPU-6050) ---
// En Arduino Mega: SDA = pin 20, SCL = pin 21
#define MPU_DIR        0x68
#define SENSIBILIDAD_Z 16384  // Ajusta este valor si quieres mas o menos amplitud en el plot

// --- Configuracion del Plot (parte superior) ---
#define PLOT_X_EJE     20
#define PLOT_X_FIN_EJE 270
#define PLOT_Y_MIN     15
#define PLOT_Y_MAX     140
#define PLOT_Y_CERO    77     // Punto medio entre 15 y 140
#define PLOT_X_INI     24
#define PLOT_X_FIN     260    // Posicion X del punto oscilante (24 + 59 * 4 = 260)
#define PASO_X         4
#define NUM_PUNTOS     60

// --- Configuracion de los 3 botones (parte inferior) ---
#define BTN_Y  170
#define BTN_H  40
#define BTN_W  96
#define BTN1_X 8
#define BTN2_X 112
#define BTN3_X 216

Adafruit_TFTLCD tft(LCD_CS, LCD_CD, LCD_WR, LCD_RD, LCD_RESET);
TouchScreen ts = TouchScreen(XP, YP, XM, YM, 300);

// Variables de estado
int historialY[NUM_PUNTOS];
long zCero = 16384;
unsigned long ultimoPlot = 0;

// ---------------------------------------------------------------------------
// Inicializa el GY-521 y calcula su valor de reposo en el eje Z
// ---------------------------------------------------------------------------
void iniciarGY521() {
  Wire.begin();
  Wire.beginTransmission(MPU_DIR);
  Wire.write(0x6B);  // Registro de encendido (PWR_MGMT_1)
  Wire.write(0);     // Despertar el sensor
  byte error = Wire.endTransmission(true);

  if (error == 0) {
    delay(50);
    long suma = 0;
    for (int i = 0; i < 20; i++) {
      suma += leerZ_GY521();
      delay(5);
    }
    zCero = suma / 20;
  } else {
    Serial.println("Aviso: GY-521 no detectado en I2C (usando valor base)");
    zCero = 16384;
  }
}

// ---------------------------------------------------------------------------
// Lee la aceleracion cruda del eje Z del GY-521 (registros 0x3F y 0x40)
// ---------------------------------------------------------------------------
int16_t leerZ_GY521() {
  Wire.beginTransmission(MPU_DIR);
  Wire.write(0x3F);  // ACCEL_ZOUT_H
  if (Wire.endTransmission(false) != 0) {
    return (int16_t)zCero;
  }

  Wire.requestFrom(MPU_DIR, 2, true);
  if (Wire.available() == 2) {
    int16_t z = (Wire.read() << 8) | Wire.read();
    return z;
  }
  return (int16_t)zCero;
}

// ---------------------------------------------------------------------------
// Dibuja los ejes del plot y deja la linea inicial centrada en cero
// ---------------------------------------------------------------------------
void dibujarEjesPlot() {
  for (int i = 0; i < NUM_PUNTOS; i++) {
    historialY[i] = PLOT_Y_CERO;
  }

  // Eje vertical (x = 20, de y = 15 a 140) y horizontal (y = 140, de x = 20 a 270)
  tft.drawLine(PLOT_X_EJE, PLOT_Y_MIN, PLOT_X_EJE, PLOT_Y_MAX, WHITE);
  tft.drawLine(PLOT_X_EJE, PLOT_Y_MAX, PLOT_X_FIN_EJE, PLOT_Y_MAX, WHITE);

  // Marca de cero en el punto medio del eje vertical
  tft.drawLine(PLOT_X_EJE - 3, PLOT_Y_CERO, PLOT_X_EJE + 3, PLOT_Y_CERO, WHITE);

  // Etiquetas "Z" y "0" fuera del area de dibujo
  tft.setTextSize(1);
  tft.setTextColor(WHITE);
  tft.setCursor(8, PLOT_Y_MIN);
  tft.print("Z");
  tft.setCursor(8, PLOT_Y_CERO - 3);
  tft.print("0");

  // Punto inicial en x = 260
  tft.fillCircle(PLOT_X_FIN, PLOT_Y_CERO, 3, YELLOW);
}

// ---------------------------------------------------------------------------
// Lee Z, desplaza la grafica hacia la izquierda y dibuja el punto en x = 260
// ---------------------------------------------------------------------------
void actualizarPlot() {
  long deltaZ = (long)leerZ_GY521() - zCero;
  int nuevaY = map(deltaZ, -SENSIBILIDAD_Z, SENSIBILIDAD_Z, PLOT_Y_MAX - 4, PLOT_Y_MIN + 4);
  nuevaY = constrain(nuevaY, PLOT_Y_MIN + 4, PLOT_Y_MAX - 4);

  // 1. Borrar el punto amarillo anterior
  tft.fillCircle(PLOT_X_FIN, historialY[NUM_PUNTOS - 1], 3, BLACK);

  // 2. Borrar la linea anterior y desplazar puntos a la izquierda
  for (int i = 0; i < NUM_PUNTOS - 1; i++) {
    int x1 = PLOT_X_INI + i * PASO_X;
    int x2 = x1 + PASO_X;
    tft.drawLine(x1, historialY[i], x2, historialY[i + 1], BLACK);
    historialY[i] = historialY[i + 1];
  }

  // 3. Guardar el nuevo valor al final (x = 260)
  historialY[NUM_PUNTOS - 1] = nuevaY;

  // 4. Dibujar la nueva linea desplazada
  for (int i = 0; i < NUM_PUNTOS - 1; i++) {
    int x1 = PLOT_X_INI + i * PASO_X;
    int x2 = x1 + PASO_X;
    tft.drawLine(x1, historialY[i], x2, historialY[i + 1], CYAN);
  }

  // 5. Dibujar el punto actual en x = 260
  tft.fillCircle(PLOT_X_FIN, nuevaY, 3, YELLOW);
}

// ---------------------------------------------------------------------------
// Dibuja un boton rectangular con borde blanco y texto centrado
// ---------------------------------------------------------------------------
void dibujarUnBoton(int x, uint16_t color, const char* texto) {
  tft.fillRect(x, BTN_Y, BTN_W, BTN_H, color);
  tft.drawRect(x, BTN_Y, BTN_W, BTN_H, WHITE);
  tft.setCursor(x + 23, BTN_Y + 8);
  tft.setTextColor(WHITE);
  tft.setTextSize(3);
  tft.print(texto);
}

// ---------------------------------------------------------------------------
// Dibuja los 3 botones inferiores: MAX (rojo), MED (magenta), MIN (verde)
// ---------------------------------------------------------------------------
void dibujarBotones() {
  dibujarUnBoton(BTN1_X, RED, "MAX");
  dibujarUnBoton(BTN2_X, MAGENTA, "MED");
  dibujarUnBoton(BTN3_X, GREEN, "MIN");
}

// ---------------------------------------------------------------------------
// Animacion momentanea al pulsar: borde negro entre el blanco y el color
// ---------------------------------------------------------------------------
void animarBoton(int x, uint16_t color, const char* nombre) {
  // Borde negro interior (3 px) durante un instante
  for (int b = 1; b <= 3; b++) {
    tft.drawRect(x + b, BTN_Y + b, BTN_W - 2 * b, BTN_H - 2 * b, BLACK);
  }
  delay(150);

  // Restaurar el borde interior con el color original del boton
  for (int b = 1; b <= 3; b++) {
    tft.drawRect(x + b, BTN_Y + b, BTN_W - 2 * b, BTN_H - 2 * b, color);
  }

  Serial.print("Boton pulsado: ");
  Serial.println(nombre);
}

void setup() {
  Serial.begin(9600);
  Serial.print("Starting...");

  iniciarGY521();

  tft.reset();
  tft.begin(0x9341);
  tft.setRotation(1);

  // Pantalla de bienvenida durante 3 segundos
  tft.fillScreen(BLACK);
  tft.drawRect(0, 0, 319, 240, WHITE);

  tft.setTextSize(2);
  tft.setTextColor(WHITE);
  tft.setCursor(52, 45);
  tft.print("Coche Radiocontrol");

  tft.setTextColor(CYAN);
  tft.setCursor(64, 90);
  tft.print("Amortiguador DCC");

  tft.drawLine(40, 125, 280, 125, WHITE);

  tft.setTextColor(WHITE);
  tft.setCursor(76, 145);
  tft.print("Aymar Martinez");

  tft.setCursor(88, 175);
  tft.print("Iker Latorre");

  delay(3000);

  // Pasar directamente a la pantalla del plot y los 3 botones
  tft.fillScreen(BLACK);
  dibujarEjesPlot();
  dibujarBotones();
  ultimoPlot = millis();
}

void loop() {
  TSPoint p = ts.getPoint();  // Get touch point

  // Importante: restaurar los pines compartidos justo despues de leer el tactil
  pinMode(XM, OUTPUT);
  pinMode(YP, OUTPUT);

  if (p.z > ts.pressureThreshhold) {
    p.x = map(p.x, TS_MINX, TS_MAXX, 0, 320);
    p.y = map(p.y, TS_MINY, TS_MAXY, 0, 240);

    Serial.print("X = "); Serial.print(p.x);
    Serial.print("\tY = "); Serial.print(p.y);
    Serial.print("\n");

    // Detectar pulsacion en MAX, MED o MIN
    if (p.y >= BTN_Y && p.y <= BTN_Y + BTN_H) {
      if (p.x >= BTN1_X && p.x <= BTN1_X + BTN_W) {
        animarBoton(BTN1_X, RED, "MAX");
        // Aqui puedes anadir la accion para MAX
      } else if (p.x >= BTN2_X && p.x <= BTN2_X + BTN_W) {
        animarBoton(BTN2_X, MAGENTA, "MED");
        // Aqui puedes anadir la accion para MED
      } else if (p.x >= BTN3_X && p.x <= BTN3_X + BTN_W) {
        animarBoton(BTN3_X, GREEN, "MIN");
        // Aqui puedes anadir la accion para MIN
      }
    }
    delay(10);
  }

  // Actualizar el plot del eje Z cada 50 ms
  if (millis() - ultimoPlot >= 50) {
    ultimoPlot = millis();
    actualizarPlot();
  }
}
