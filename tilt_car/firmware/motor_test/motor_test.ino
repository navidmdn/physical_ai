// =====================================================================
//  Tilt Car — motor bench test  (Phase 3 of BUILD_GUIDE.md)
//
//  Board : "AI Thinker ESP32-CAM"   (Arduino-ESP32 core 3.x or 4.x)
//  Flash it on the ESP32-CAM-MB, then UNPLUG it from the MB and wire it
//  with jumpers:   power bank 5V/GND -> DRV8833 VCC/GND + ESP32-CAM 5V/GND
//                  IO12->IN1  IO13->IN2  (left motor on OUT1/OUT2)
//                  IO14->IN3  IO15->IN4  (right motor on OUT3/OUT4)
//                  DRV8833 EEP -> 5V  (sleep pin; motors stay off if it floats)
//
//  What it does (loops forever, motors off the ground!):
//    boot      : flash LED flickers 10x very fast
//    step 1..4 : LEFT fwd, LEFT back, RIGHT fwd, RIGHT back   (LED blinks N times first)
//    step 5    : both fwd, ramping 0 -> full -> 0
//    step 6    : pivot left / pivot right
//
//  If you ever see the 10x boot flicker in the middle of the sequence,
//  the ESP32 reset -> the motors are pulling the 5 V rail down. Check the
//  470 uF cap, the wiring, or lower MAX_DUTY.
// =====================================================================

const int PIN_L1 = 12, PIN_L2 = 13;   // IO12 must stay LOW at boot (DRV8833 pull-downs do this)
const int PIN_R1 = 14, PIN_R2 = 15;
const int PIN_LED = 4;                // on-board flash LED (very bright)

const uint32_t PWM_FREQ = 20000;      // 20 kHz: inaudible
const uint8_t  PWM_BITS = 8;
const int      MAX_DUTY = 255;

// Channels 4..7 -> LEDC timers 2/3, leaving timer 0 free for the camera clock
// (same allocation as the real firmware, so this test is representative).
void pwmPin(int pin, int ch) {
  digitalWrite(pin, LOW);
  ledcAttachChannel(pin, PWM_FREQ, PWM_BITS, ch);
  ledcWrite(pin, 0);
}

// speed -255..255. "Slow decay" drive: one input held HIGH, the other PWM'd.
// This gives much better low-speed control on TT motors than coast PWM.
void setMotor(int in1, int in2, int speed) {
  speed = constrain(speed, -255, 255);
  if (speed > 0)      { ledcWrite(in1, 255);          ledcWrite(in2, 255 - speed); }
  else if (speed < 0) { ledcWrite(in1, 255 + speed);  ledcWrite(in2, 255); }
  else                { ledcWrite(in1, 0);            ledcWrite(in2, 0); }     // coast
}
void drive(int l, int r) { setMotor(PIN_L1, PIN_L2, l); setMotor(PIN_R1, PIN_R2, r); }

void blink(int n, int onMs = 60, int offMs = 200) {
  for (int i = 0; i < n; i++) { digitalWrite(PIN_LED, HIGH); delay(onMs); digitalWrite(PIN_LED, LOW); delay(offMs); }
}

void step(int n, int l, int r, int ms) {
  Serial.printf("step %d: L=%d R=%d\n", n, l, r);
  blink(n);
  delay(400);
  for (int p = 10; p <= 100; p += 10) { drive(l * p / 100, r * p / 100); delay(25); }  // soft start
  delay(ms);
  drive(0, 0);
  delay(800);
}

void setup() {
  // Motors off before anything else
  for (int p : {PIN_L1, PIN_L2, PIN_R1, PIN_R2}) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  pinMode(PIN_LED, OUTPUT); digitalWrite(PIN_LED, LOW);
  Serial.begin(115200);
  pwmPin(PIN_L1, 4); pwmPin(PIN_L2, 5); pwmPin(PIN_R1, 6); pwmPin(PIN_R2, 7);
  Serial.println("\nmotor_test boot");
  blink(10, 25, 45);         // boot signature: unlike any step's 1..6 slow blinks
  delay(1500);
}

void loop() {
  step(1,  MAX_DUTY, 0, 1500);
  step(2, -MAX_DUTY, 0, 1500);
  step(3, 0,  MAX_DUTY, 1500);
  step(4, 0, -MAX_DUTY, 1500);

  // ramp both: find the duty where the wheels start turning (printed on Serial)
  Serial.println("step 5: ramp");
  blink(5); delay(400);
  for (int d = 0; d <= MAX_DUTY; d += 5)  { drive(d, d); Serial.printf("duty %d\n", d); delay(60); }
  for (int d = MAX_DUTY; d >= 0; d -= 5)  { drive(d, d); delay(30); }
  drive(0, 0); delay(800);

  step(6, -MAX_DUTY, MAX_DUTY, 1000);   // pivot left
  step(6,  MAX_DUTY, -MAX_DUTY, 1000);  // pivot right
  delay(2000);
}
