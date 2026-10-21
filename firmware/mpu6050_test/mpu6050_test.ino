#include <Wire.h>
#include <U8g2lib.h>

#if defined(ESP8266)
  // ESP8266 default I2C pins
  #define PIN_SDA D2
  #define PIN_SCL D1
#else
  // XIAO ESP32-C3 pins
  #define PIN_SDA 6
  #define PIN_SCL 7
#endif

// The smartwatch uses this exact 4-bit grayscale SSD1327 constructor
U8G2_SSD1327_MIDAS_128X128_F_HW_I2C u8g2(U8G2_R0, /* reset= */ U8X8_PIN_NONE);

void setup() {
  Serial.begin(115200);
  while (!Serial) { delay(10); }
  Serial.println("\n\n--- OLED SSD1327 Diagnostic Test ---");

  #if defined(ESP8266)
    Wire.begin(PIN_SDA, PIN_SCL);
  #else
    Wire.begin(); // Uses default SDA=6, SCL=7 for XIAO ESP32-C3
  #endif

  // Exact same init sequence as smartwatch firmware
  u8g2.setBusClock(400000); 
  u8g2.begin();
  u8g2.setContrast(200); 
  
  Serial.println("OLED Initialized. Drawing test pattern...");
}

void loop() {
  u8g2.clearBuffer();
  
  // The actual watch glass is usually 128x96, even though the driver is 128x128.
  // We'll draw a border around 128x96 to see if the edges are aligned.
  u8g2.drawFrame(0, 0, 128, 96);
  
  // Draw an X to test pixel geometry
  u8g2.drawLine(0, 0, 127, 95);
  u8g2.drawLine(0, 95, 127, 0);
  
  // Draw text
  u8g2.setFont(u8g2_font_ncenB08_tr);
  u8g2.drawStr(34, 40, "OLED OK!");
  
  #if defined(ESP8266)
    u8g2.drawStr(36, 60, "ESP8266");
  #else
    u8g2.drawStr(36, 60, "ESP32-C3");
  #endif
  
  u8g2.sendBuffer();
  
  Serial.println("Tick...");
  delay(1000);
}
