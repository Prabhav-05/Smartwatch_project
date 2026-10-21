// Button and Motor Test
// Button on D0 (GPIO 2) — D3/GPIO5 is now the MPU6050 INT line
// Motor on D7 (GPIO 20)

const int BUTTON_PIN = 2;
const int MOTOR_PIN = 20;

int lastButtonState = HIGH;
unsigned long lastDebounceTime = 0;
unsigned long debounceDelay = 50;

void setup() {
  Serial.begin(115200);
  
  // Set up button with internal pull-up resistor
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  
  // Set up motor output
  pinMode(MOTOR_PIN, OUTPUT);
  digitalWrite(MOTOR_PIN, LOW); // Ensure motor is off initially
  
  Serial.println("Button & Motor Test Started!");
  Serial.println("Press the button on D0 to vibrate the motor on D7.");
}

void loop() {
  // Read the state of the switch into a local variable:
  int reading = digitalRead(BUTTON_PIN);

  // Check to see if you just pressed the button
  // (i.e. the input went from HIGH to LOW), and you've waited long enough
  // since the last press to ignore any noise:
  if (reading != lastButtonState) {
    lastDebounceTime = millis();
  }

  if ((millis() - lastDebounceTime) > debounceDelay) {
    // if the button state has changed:
    if (reading == LOW) {
      // Button is pressed (LOW because of INPUT_PULLUP)
      Serial.println("Button Clicked! Vibrating...");
      digitalWrite(MOTOR_PIN, HIGH);
    } else {
      // Button is released
      digitalWrite(MOTOR_PIN, LOW);
    }
  }

  lastButtonState = reading;
}
