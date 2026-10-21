#define PIN_BUTTON 2  // D0 = GPIO 2 (D3/GPIO5 is now the MPU6050 INT line)

volatile uint32_t isrCount = 0;
void IRAM_ATTR testISR() {
  isrCount++;
}

void setup() {
  Serial.begin(115200);
  delay(1000); // Wait for Serial Monitor to open
  
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_BUTTON), testISR, FALLING);
  
  Serial.println("\n\n===================================");
  Serial.println("  Hardware Button Diagnostic Test  ");
  Serial.println("===================================");
  Serial.println("Monitoring GPIO 2 (D0)...");
  Serial.println("Wiring: Connect Button between D0 and GND.");
  Serial.println("-----------------------------------");
}

void loop() {
  static uint32_t lastCount = 0;
  if (isrCount != lastCount) {
    Serial.printf("INTERRUPT FIRED! Total presses: %lu\n", isrCount);
    lastCount = isrCount;
  }

  static int lastState = HIGH;
  static unsigned long lastChangeMs = 0;
  
  int currentState = digitalRead(PIN_BUTTON);
  unsigned long now = millis();
  
  // Print whenever the state changes (detects bounces and physical presses)
  if (currentState != lastState) {
    unsigned long timeSinceLastChange = now - lastChangeMs;
    
    if (currentState == LOW) {
      Serial.print("["); Serial.print(now); Serial.print(" ms] ");
      Serial.print("↓ PRESSED  (Pin LOW)  | ");
    } else {
      Serial.print("["); Serial.print(now); Serial.print(" ms] ");
      Serial.print("↑ RELEASED (Pin HIGH) | ");
    }
    
    Serial.print("Held state for: ");
    Serial.print(timeSinceLastChange);
    Serial.println(" ms");
    
    // If state changes faster than 5ms, it's bouncing or electrical noise
    if (timeSinceLastChange > 0 && timeSinceLastChange < 5) {
      Serial.println("  >>> WARNING: VERY FAST BOUNCE OR NOISE DETECTED! <<<");
    }
    
    lastState = currentState;
    lastChangeMs = now;
  }
}
