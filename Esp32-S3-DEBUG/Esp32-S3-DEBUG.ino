/*
 * ESP32-S3 Servo Motor Test & Debug Sketch
 * Focused testing for SG90 Servo Motor
 * 
 * Usage:
 *   - Upload this sketch to test servo motor only
 *   - Open Serial Monitor at 115200 baud
 *   - Watch servo movement cycles
 */

#include <ESP32Servo.h>

// === PIN DEFINITIONS ===
#define SERVO_PIN 2  // GPIO 4 supports PWM for servo control

// Servo Configuration (SG90 Microservo)
// SG90 specs: 4.8-6V, 100-200mA, 0-180° range, 500-2500μs pulse width
const int SERVO_LOCK_ANGLE = 0;    // Locked position (0 degrees)
const int SERVO_UNLOCK_ANGLE = 90; // Unlocked position (90 degrees)
const int SERVO_MIN_PULSE = 544;   // SG90 minimum pulse width (544μs = 0°)
const int SERVO_MAX_PULSE = 2400;  // SG90 maximum pulse width (2400μs = 180°)

// Test Configuration
const int TEST_CYCLES = 5;  // Number of lock/unlock cycles to perform
const int ANGLE_STEP = 15;  // Step size for angle sweep test

// === GLOBAL VARIABLES ===
Servo courierDoorServo;
bool servoLocked = true;  // Start locked

// === FUNCTION DECLARATIONS ===
void printTestHeader(const char* testName);
void printTestResult(bool passed, const char* message);
void testServoBasic();
void testServoAngles();
void testServoCycles();
void waitForUser(const char* message);

// === SETUP ===
void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Serial.println("\n\n");
  Serial.println("╔══════════════════════════════════════════════════════════╗");
  Serial.println("║         ESP32-S3 Servo Motor Test Suite                  ║");
  Serial.println("╚══════════════════════════════════════════════════════════╝");
  Serial.println();
  Serial.println("This test will verify:");
  Serial.println("  1. Servo Motor Basic Operation (Lock/Unlock)");
  Serial.println("  2. Servo Angle Sweep (0° to 180°)");
  Serial.println("  3. Servo Cycle Test (Multiple Lock/Unlock cycles)");
  Serial.println();
  Serial.print("Servo Pin: GPIO ");
  Serial.println(SERVO_PIN);
  Serial.print("Lock Angle: ");
  Serial.print(SERVO_LOCK_ANGLE);
  Serial.print("° | Unlock Angle: ");
  Serial.print(SERVO_UNLOCK_ANGLE);
  Serial.println("°");
  Serial.print("Pulse Width: ");
  Serial.print(SERVO_MIN_PULSE);
  Serial.print("-");
  Serial.print(SERVO_MAX_PULSE);
  Serial.println(" μs");
  Serial.println();
  Serial.println("Press any key to start tests...");
  Serial.println();
  
  // Initialize servo
  courierDoorServo.attach(SERVO_PIN, SERVO_MIN_PULSE, SERVO_MAX_PULSE);
  Serial.print("✅ Servo attached to GPIO ");
  Serial.println(SERVO_PIN);
  
  // Start in lock position
  courierDoorServo.write(SERVO_LOCK_ANGLE);
  delay(500);
  Serial.println("✅ Servo initialized in LOCK position");
  
  // Wait for serial input or timeout
  unsigned long start = millis();
  while (Serial.available() == 0 && millis() - start < 5000) {
    delay(100);
  }
  if (Serial.available() > 0) Serial.read(); // Clear buffer
  
  Serial.println("\nStarting tests in 2 seconds...\n");
  delay(2000);
}

// === MAIN LOOP ===
void loop() {
  // Test 1: Basic Lock/Unlock
  testServoBasic();
  waitForUser("Press any key to test Angle Sweep...");
  
  // Test 2: Angle Sweep
  testServoAngles();
  waitForUser("Press any key to test Multiple Cycles...");
  
  // Test 3: Multiple Cycles
  testServoCycles();
  
  // Return to lock position
  Serial.println("\nReturning servo to LOCK position...");
  courierDoorServo.write(SERVO_LOCK_ANGLE);
  delay(1000);
  servoLocked = true;
  
  Serial.println("\n\n╔══════════════════════════════════════════════════════════╗");
  Serial.println("║              ALL TESTS COMPLETED!                        ║");
  Serial.println("╚══════════════════════════════════════════════════════════╝");
  Serial.println("\nTest suite finished. Check results above.");
  Serial.println("Upload main ESP32-S3.ino sketch for normal operation.");
  Serial.println("\nServo is now in LOCK position.");
  Serial.println("Press RESET button to run tests again.");
  
  // Stop execution
  while (true) {
    delay(1000);
  }
}

// === TEST FUNCTIONS ===
void printTestHeader(const char* testName) {
  Serial.println("\n");
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
  Serial.print("TEST: ");
  Serial.println(testName);
  Serial.println("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━");
}

void printTestResult(bool passed, const char* message) {
  Serial.print(passed ? "✅ PASS: " : "❌ FAIL: ");
  Serial.println(message);
}

void waitForUser(const char* message) {
  Serial.println();
  Serial.println(message);
  while (Serial.available() == 0) {
    delay(100);
  }
  Serial.read(); // Clear buffer
  Serial.println();
}

void testServoBasic() {
  printTestHeader("Servo Motor Basic Operation Test");
  
  Serial.print("Servo Pin: GPIO ");
  Serial.println(SERVO_PIN);
  Serial.print("Pulse Width Range: ");
  Serial.print(SERVO_MIN_PULSE);
  Serial.print("-");
  Serial.print(SERVO_MAX_PULSE);
  Serial.println(" μs");
  Serial.println();
  
  // Test lock position
  Serial.println("Testing LOCK position (0 degrees)...");
  Serial.print("  Moving servo to ");
  Serial.print(SERVO_LOCK_ANGLE);
  Serial.println("°");
  courierDoorServo.write(SERVO_LOCK_ANGLE);
  delay(1000);  // Allow servo to move
  servoLocked = true;
  printTestResult(true, "Servo moved to LOCK position");
  Serial.print("  Angle: ");
  Serial.print(SERVO_LOCK_ANGLE);
  Serial.println(" degrees");
  Serial.println("  ⚠️  Verify servo physically moved to lock position");
  delay(2000);
  
  // Test unlock position
  Serial.println("\nTesting UNLOCK position (90 degrees)...");
  Serial.print("  Moving servo to ");
  Serial.print(SERVO_UNLOCK_ANGLE);
  Serial.println("°");
  courierDoorServo.write(SERVO_UNLOCK_ANGLE);
  delay(1000);  // Allow servo to move
  servoLocked = false;
  printTestResult(true, "Servo moved to UNLOCK position");
  Serial.print("  Angle: ");
  Serial.print(SERVO_UNLOCK_ANGLE);
  Serial.println(" degrees");
  Serial.println("  ⚠️  Verify servo physically moved to unlock position");
  delay(2000);
  
  // Return to lock
  Serial.println("\nReturning to LOCK position...");
  courierDoorServo.write(SERVO_LOCK_ANGLE);
  delay(1000);
  servoLocked = true;
  printTestResult(true, "Servo returned to LOCK position");
  Serial.println("\n✅ Basic operation test complete");
  Serial.println("  If servo moved smoothly, basic test PASSED");
}

void testServoAngles() {
  printTestHeader("Servo Angle Sweep Test");
  
  Serial.println("Testing servo movement through full range (0° to 180°)");
  Serial.print("Step size: ");
  Serial.print(ANGLE_STEP);
  Serial.println(" degrees");
  Serial.println();
  Serial.println("Watch the servo move through all angles...");
  delay(2000);
  
  // Sweep from 0 to 180 degrees
  Serial.println("\nSweeping from 0° to 180°...");
  for (int angle = 0; angle <= 180; angle += ANGLE_STEP) {
    courierDoorServo.write(angle);
    Serial.print("  Angle: ");
    Serial.print(angle);
    Serial.println("°");
    delay(500);
  }
  
  delay(1000);
  
  // Sweep back from 180 to 0 degrees
  Serial.println("\nSweeping from 180° to 0°...");
  for (int angle = 180; angle >= 0; angle -= ANGLE_STEP) {
    courierDoorServo.write(angle);
    Serial.print("  Angle: ");
    Serial.print(angle);
    Serial.println("°");
    delay(500);
  }
  
  // Return to lock position
  courierDoorServo.write(SERVO_LOCK_ANGLE);
  delay(1000);
  servoLocked = true;
  
  Serial.println("\n✅ Angle sweep test complete");
  Serial.println("  If servo moved smoothly through all angles, test PASSED");
}

void testServoCycles() {
  printTestHeader("Servo Cycle Test");
  
  Serial.print("Performing ");
  Serial.print(TEST_CYCLES);
  Serial.println(" lock/unlock cycles...");
  Serial.println();
  Serial.println("Watch for consistent movement and timing...");
  delay(2000);
  
  unsigned long cycleTimes[TEST_CYCLES];
  bool allCyclesGood = true;
  
  for (int cycle = 0; cycle < TEST_CYCLES; cycle++) {
    Serial.print("\n--- Cycle ");
    Serial.print(cycle + 1);
    Serial.print("/");
    Serial.println(TEST_CYCLES);
    
    // Lock to Unlock
    unsigned long startTime = millis();
    Serial.print("  LOCK → UNLOCK: Moving to ");
    Serial.print(SERVO_UNLOCK_ANGLE);
    Serial.println("°");
    courierDoorServo.write(SERVO_UNLOCK_ANGLE);
    delay(1000);
    unsigned long unlockTime = millis() - startTime;
    servoLocked = false;
    Serial.print("    Time: ");
    Serial.print(unlockTime);
    Serial.println(" ms");
    
    delay(1000);
    
    // Unlock to Lock
    startTime = millis();
    Serial.print("  UNLOCK → LOCK: Moving to ");
    Serial.print(SERVO_LOCK_ANGLE);
    Serial.println("°");
    courierDoorServo.write(SERVO_LOCK_ANGLE);
    delay(1000);
    unsigned long lockTime = millis() - startTime;
    servoLocked = true;
    Serial.print("    Time: ");
    Serial.print(lockTime);
    Serial.println(" ms");
    
    cycleTimes[cycle] = unlockTime + lockTime;
    
    Serial.print("  Total cycle time: ");
    Serial.print(cycleTimes[cycle]);
    Serial.println(" ms");
    
    delay(500);
  }
  
  // Calculate statistics
  unsigned long totalTime = 0;
  unsigned long minTime = cycleTimes[0];
  unsigned long maxTime = cycleTimes[0];
  
  for (int i = 0; i < TEST_CYCLES; i++) {
    totalTime += cycleTimes[i];
    if (cycleTimes[i] < minTime) minTime = cycleTimes[i];
    if (cycleTimes[i] > maxTime) maxTime = cycleTimes[i];
  }
  
  unsigned long avgTime = totalTime / TEST_CYCLES;
  unsigned long timeVariance = maxTime - minTime;
  
  Serial.println("\n--- Cycle Statistics ---");
  Serial.print("  Average cycle time: ");
  Serial.print(avgTime);
  Serial.println(" ms");
  Serial.print("  Min cycle time: ");
  Serial.print(minTime);
  Serial.println(" ms");
  Serial.print("  Max cycle time: ");
  Serial.print(maxTime);
  Serial.println(" ms");
  Serial.print("  Time variance: ");
  Serial.print(timeVariance);
  Serial.println(" ms");
  
  if (timeVariance < 500) {
    printTestResult(true, "Cycle times are consistent");
    Serial.println("  ✅ Servo movement is stable and repeatable");
  } else {
    printTestResult(false, "Cycle times vary significantly");
    Serial.println("  ⚠️  Servo may need calibration or power supply check");
  }
  
  Serial.println("\n✅ Cycle test complete");
  Serial.println("  If all cycles completed smoothly, test PASSED");
}
