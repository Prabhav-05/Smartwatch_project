#include <Wire.h>

void setup() {
  Serial.begin(115200);
  while (!Serial); // Wait for serial monitor
  
  Serial.println("\nI2C Scanner");
  Wire.begin(); // uses default SDA/SCL (D4=GPIO6, D5=GPIO7 on XIAO ESP32C3)
}

void loop() {
  byte error, address;
  int nDevices;

  Serial.println("Scanning...");

  nDevices = 0;
  for(address = 1; address < 127; address++ ) {
    Wire.beginTransmission(address);
    error = Wire.endTransmission();

    if (error == 0) {
      Serial.print("I2C device found at address 0x");
      if (address < 16) {
        Serial.print("0");
      }
      Serial.print(address, HEX);
      
      // Match against known smartwatch addresses
      if (address == 0x3C) {
        Serial.print("  -> (Expected: OLED Display)");
      } else if (address == 0x68) {
        Serial.print("  -> (Expected: RTC or MPU6050 with AD0=GND)");
      } else if (address == 0x69) {
        Serial.print("  -> (Expected: MPU6050 with AD0=VCC)");
      }
      Serial.println(" !");

      nDevices++;
    }
    else if (error == 4) {
      Serial.print("Unknown error at address 0x");
      if (address < 16) {
        Serial.print("0");
      }
      Serial.println(address, HEX);
    }    
  }
  
  if (nDevices == 0) {
    Serial.println("No I2C devices found\n");
  } else {
    Serial.println("done\n");
  }

  delay(5000); // Wait 5 seconds for next scan
}
