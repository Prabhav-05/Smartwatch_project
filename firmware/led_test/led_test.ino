// =============================================================================
// led_test.ino
//
// Simple diagnostic sketch to verify that D0, D1, D3, and D10 are working
// and not fried. It toggles all 4 pins HIGH and LOW every second.
//
// Test by connecting an LED (with a 220-330 ohm resistor) between each pin
// and GND, or by measuring the voltage with a multimeter.
// =============================================================================

#include <Arduino.h>

// XIAO ESP32-C3 Pin Mappings
#define PIN_D0  2
#define PIN_D1  3
#define PIN_D3  5
#define PIN_D10 10

void setup() {
    Serial.begin(115200);
    delay(2000);
    Serial.println("\n==============================================");
    Serial.println("=== LED Diagnostic Test for D0, D1, D3, D10 ===");
    Serial.println("==============================================\n");

    // Configure all test pins as outputs
    pinMode(PIN_D0, OUTPUT);
    pinMode(PIN_D1, OUTPUT);
    pinMode(PIN_D3, OUTPUT);
    pinMode(PIN_D10, OUTPUT);

    Serial.println("Pins configured as OUTPUT.");
}

void loop() {
    Serial.println("Turning pins HIGH (3.3V)...");
    digitalWrite(PIN_D0, HIGH);
    digitalWrite(PIN_D1, HIGH);
    digitalWrite(PIN_D3, HIGH);
    digitalWrite(PIN_D10, HIGH);
    
    delay(1000); // Wait 1 second
    
    Serial.println("Turning pins LOW (0V)...");
    digitalWrite(PIN_D0, LOW);
    digitalWrite(PIN_D1, LOW);
    digitalWrite(PIN_D3, LOW);
    digitalWrite(PIN_D10, LOW);
    
    delay(1000); // Wait 1 second
}
