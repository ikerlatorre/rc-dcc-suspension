   //////////////////////////////////////////////
  //        2.8" TOUCH SCREEN DEMO            //
 //                                          //
//           http://www.educ8s.tv           //
/////////////////////////////////////////////

#include <Adafruit_TFTLCD.h>
#include <Adafruit_GFX.h>
#include <TouchScreen.h>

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

Adafruit_TFTLCD tft(LCD_CS, LCD_CD, LCD_WR, LCD_RD, LCD_RESET);
TouchScreen ts = TouchScreen(XP, YP, XM, YM, 300);

boolean buttonEnabled = true;

void setup() {
  Serial.begin(9600);
  Serial.println("Starting...");

  tft.reset();
  delay(150);
  tft.begin(0x9341);
  tft.setRotation(1);

  tft.fillScreen(BLACK);

  // Draw white frame
  tft.drawRect(0, 0, 320, 240, WHITE);

  // Print "Hello" Text
  tft.setCursor(100, 30);
  tft.setTextColor(WHITE);
  tft.setTextSize(4);
  tft.print("Hello");

  // Print "YouTube!" text
  tft.setCursor(80, 100);
  tft.setTextColor(RED);
  tft.setTextSize(4);
  tft.print("YouTube!");

  // Create Red Button
  tft.fillRect(60, 180, 200, 40, RED);
  tft.drawRect(60, 180, 200, 40, WHITE);
  tft.setCursor(80, 188);
  tft.setTextColor(WHITE);
  tft.setTextSize(3);
  tft.print("Iker es GAY?");
}

void loop() {
  TSPoint p = ts.getPoint();  // Get touch point

  // Restore shared LCD pins (A3=CS, A2=CD) to OUTPUT immediately after touch read
  pinMode(XM, OUTPUT);
  pinMode(YP, OUTPUT);

  if (p.z > ts.pressureThreshhold) {
    Serial.print("X = "); Serial.print(p.x);
    Serial.print("\tY = "); Serial.print(p.y);
    Serial.print("\n");

    p.x = map(p.x, TS_MAXX, TS_MINX, 0, 320);
    p.y = map(p.y, TS_MAXY, TS_MINY, 0, 240);

    if (p.x > 600 && p.x < 800 && p.y > 700 && p.y < 800 && buttonEnabled) {
      buttonEnabled = false; // Disable button

      // Erase the screen
      tft.fillScreen(BLACK);

      // Draw frame
      tft.drawRect(0, 0, 320, 240, WHITE);

      tft.setCursor(50, 50);
      tft.setTextColor(WHITE);
      tft.setTextSize(3);
      tft.print("SIII a iker le encantan las pollas");
    }
    delay(10);
  }
}