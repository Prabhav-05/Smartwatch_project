#define PIN_MOTOR 20 // D7 = GPIO 20

void setup() {
  Serial.begin(115200);
  delay(1000);
  
  pinMode(PIN_MOTOR, OUTPUT);
  digitalWrite(PIN_MOTOR, LOW);
  
  Serial.println("===============================");
  Serial.println("  Motor Hardware Diagnostic    ");
  Serial.println("===============================");
  Serial.println("Testing on GPIO 20 (D7)...");
}

void loop() {
  Serial.println("Motor ON...");
  digitalWrite(PIN_MOTOR, HIGH);
  delay(1000); // Vibrate for 1 second
  
  Serial.println("Motor OFF...");
  digitalWrite(PIN_MOTOR, LOW);
  delay(2000); // Rest for 2 seconds
}
