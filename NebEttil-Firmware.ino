/* 
 *  Neb Elttil
 *  
 *  A master clock for eurorack systems
 *  Originally By: Quinie.nl
 *  Modified heavily by: tradiuz
 */
#include <Arduino.h>
#include "hardware_configs.h"

// uClock handles the timer functions
#include <uClock.h>  

// TM1637 need for screen functions
#include <TM1637.h>
#define TM1637_DISPLAY // Display

// Handle knobby functions
#include <RotaryEncoder.h>


// EEPROM to store settings between power cycles
#include <EEPROM.h>

#define EE_CONFIG 0
#define EE_MODE 1
#define EE_RESET_BEAT 3
#define EE_BPM 16
#define EE_PPQN 32
#define EE_VALID 1  // change to wipe memory
#define INTERVAL_AUTOSAVE 30000 // 30 seconds

// These are used to output the clock on the 595 chip
// The bit are linked to the ouput as 2,4,6,8,1,3,5,7
byte outputs[8] = {
  0b00001000,  // 1
  0b10000000,  // 2
  0b00000100,  // 3
  0b01000000,  // 4
  0b00000010,  // 5
  0b00100000,  // 6
  0b00000001,  // 7
  0b00010000   // 8
  };

#define OUT_1 0b00001000
#define OUT_2 0b10000000
#define OUT_3 0b00000100
#define OUT_4 0b01000000
#define OUT_5 0b00000010
#define OUT_6 0b00100000
#define OUT_7 0b00000001
#define OUT_8 0b00010000
#define OUTPUT_CLEAR 0b00000000

utin32_t 
uint32_t trigger_clear;

float bpm = 120;  // Default BPM value 
float maxBPM = 300;
byte reset_beat = 16;
umodular::clock::uClockClass::PPQNResolution ppqn = uClock.PPQN_24; // Pulse per beat

#define PPQN_IDX 8
const umodular::clock::uClockClass::PPQNResolution ppqn_valid[PPQN_IDX] = { 
  uClock.PPQN_1, 
  uClock.PPQN_2, 
  uClock.PPQN_4, 
  uClock.PPQN_8, 
  uClock.PPQN_12, 
  uClock.PPQN_24, 
  uClock.PPQN_48, 
  uClock.PPQN_96
  };
byte ppqn_index = 0;
byte ppqn_max = 96; // maximum pulse per beat (too large will result in wierd stuff)
const uint8_t track_system = 0;


// View definitions
#define VIEW_SETUP     0
#define VIEW_BPM       1
#define VIEW_TYPE      2
#define VIEW_PPQN      4
#define VIEW_RESET     8
#define VIEW_SOURCE    16
#define VIEW_SEQUENCER 32
#define VIEW_CHANCE    64

// Mode definitions
#define MODE_CLOCK     0
#define MODE_BEAT      1
#define MODE_SEQUENCER 2
#define MODE_DIVIDER   3
#define MODE_RANDOM    4
#define MODE_IDX       5

struct NebMode {
    char name[5];
    byte outputs;
    byte resets;
    byte views;
};

struct NebMode mode_clock =  { "CLOC" ,
  0b11001100,
  0b00110011, 
  0b11111111
  };
//, mode_beat, mode_sequencer, mode_divider, mode_random;

String clockType[MODE_IDX] = { "CLOC", "BEAT", "C  B", "RAND", "SECN"}; // String values for screen clocktype
byte clock_mode = MODE_CLOCK; // current clock type



// Current view
byte view = VIEW_BPM;

TM1637 tm(TM1637_CLK_PIN, TM1637_DIO_PIN);

// Setup inputs
#define DEBOUNCE_MS 50
volatile uint32_t knob_db;
volatile bool knob_armed = false;

RotaryEncoder *knob = nullptr;

void check_knob(){
  if (!knob_armed){
    knob_db = millis();
    knob_armed = true;
  }
}

void check_position(){
  knob->tick();
}


byte limit_range_byte(byte input, byte min = 0, byte max = 255){
  if (input > min && input < max ) {
    return input;
  } else if (input > max) {
    return max;
  } else {
    return min;
  }
}

byte limit_range_float(float input, float min = 0, float max = 255){
  if (input > min && input < max ) {
    return input;
  } else if (input > max) {
    return max;
  } else {
    return min;
  }
}

bool validate_array_byte(const int32_t value, const int32_t arr[], const uint32_t length){
  for (byte b; b < length; b++){
    if (arr[b] == value) {
      return true;
    }
  }
  return false;
}

// Only update EEPROM on auto-save interval.
// Put doesn't consume writes, but no reason to call it more often.
void update_eeprom(){
  static unsigned long lastUpdate = 0;
  unsigned long now = millis();
  if (now - INTERVAL_AUTOSAVE > lastUpdate ){
   
    EEPROM.put(EE_MODE,clock_mode);
    EEPROM.put(EE_BPM,bpm);
    EEPROM.put(EE_PPQN, ppqn);
    EEPROM.put(EE_RESET_BEAT,reset_beat);
    EEPROM.put(EE_CONFIG,EE_VALID);
    lastUpdate = millis();
  }
}

void initEEPROM(){
  float _bpm;
  byte _clock_mode, _ppqn, _reset_beat;
  
  if (EEPROM[0] != 128) { 
    update_eeprom();
  } 
  
  EEPROM.get(EE_BPM,_bpm);
  EEPROM.get(EE_MODE,_clock_mode);
  EEPROM.get(EE_PPQN,_ppqn);
  EEPROM.get(EE_RESET_BEAT,_reset_beat);

  bpm = limit_range_float(_bpm, 1, MAX_BPM);
  clock_mode = limit_range_byte(_clock_mode, 0, MODE_IDX);
  reset_beat = limit_range_byte(_reset_beat, 1, 128);

  if (validate_array_byte(_ppqn, (const int32_t*) ppqn_valid, PPQN_IDX)){
    ppqn = (umodular::clock::uClockClass::PPQNResolution) _ppqn;
  } else {
    ppqn = uClock.PPQN_24;
  }
}

void setup() {
  // Set timer for internal clock

  initEEPROM();

  uClock.setOutputPPQN(ppqn);
  uClock.setTempo(bpm);
  uClock.init();
  uClock.setOnOutputPPQN(output_clock_pulse);
  

  // Set all the pins of 74HC595 as OUTPUT
  pinMode(outputLatchPin, OUTPUT);
  pinMode(outputDataPin, OUTPUT);  
  pinMode(outputClockPin, OUTPUT);
  
  pinMode(pin_start, INPUT);
  pinMode(pin_stop, INPUT);
  pinMode (ENC_S, INPUT); 
  
  knob = new RotaryEncoder(inputCLK,inputDT,RotaryEncoder::LatchMode::FOUR3);

  // Only works on non-AVR boards, but worth it for RP2040/ESP32/etc
  attachInterrupt(digitalPinToInterrupt(ENC_A), check_position, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_B), check_position, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_S), check_knob, FALLING);

  // works on all platforms, corresponds to the stop and play buttons and CV in.
  attachInterrupt(digitalPinToInterrupt(pin_stop), trigger_stop, FALLING );
  attachInterrupt(digitalPinToInterrupt(pin_start), trigger_play, FALLING );

  // Start display
  tm.begin();
  tm.setBrightness(TM1637_BRIGHTNESS);
  tm.display(" HI ");
  delay(300);
  tm.setFloatDigitCount(1);
  
  update_display();
}


void loop() {
  knob->tick();
  const uint32_t loop_start = millis();
  check_knob_button(); // Check Rotary Switch
  check_knob_rotation(); // Check Rotary 
  update_eeprom();

  if (trigger_clear < loop_start){
    outputClock(OUTPUT_CLEAR);
  }
}

void update_display(){

}

void output_clock_pulse(uint32_t tick){

}

void check_knob_button(){

}

void check_knob_rotation(){

}

void trigger_stop(){

}

void trigger_play(){

}
/*
// Check if rotary switch has been pushed
// Set the menuState
void CheckRotarySwitch() {
  currentStateSW = digitalRead(inputSW);
  if (currentStateSW != previousStateSW) {
    if (currentStateSW == 1) {
      if(menuItem > 3) {
        menuItem = 0;
      } else {
        menuItem++;
      }
      displayMenuItem();
      
    }
    previousStateSW = currentStateSW;
  }
}

// Check if rotary is turned
// Update menu item
void CheckRotary() {
  RotaryEncoder::Direction dir = knob->getDirection();
  if (dir != RotaryEncoder::Direction::NOROTATION ){
    const int8_t change = (dir == RotaryEncoder::Direction::CLOCKWISE) ? -1 : 1;
    switch(menuItem) {
        case 0:     
          UpdateBPM(change);
          break;
        case 1:
          UpdateClockType(change);
          break;
        case 2:
          Updateppqn(change);
          break;
        case 3:
          UpdateResetOnBeat(change);         
          break;
    }
      //prevPosition = currPosition;
   }   
}

// Rotary updates BPM 
void UpdateBPM(const int8_t change) {
 bpm += change;
  if (bpm > maxBPM) { 
    bpm = maxBPM;
  } 
  else if (bpm < 1) 
  {
    bpm = 1;
  }
  displayBPMBasedOnStateClock();
  uClock.setTempo(bpm);
}

// Updates pulse per beat
void Updateppqn(const int8_t change) {
  ppqn_index += change;

  ppqn = ppqn_valid[limit_range_byte(ppqn_index,0,sizeof(ppqn_valid))];
  displayppqn();
  uClock.setOutputPPQN(ppqn);

}

// Updates reset on beat
void UpdateResetOnBeat(const int8_t change) {
  resetOnBeat += change;
  if(resetOnBeat >= 255) {
    resetOnBeat = 255;
  } 
  else if (resetOnBeat < 1) 
  {
    resetOnBeat = 1;
  }
   
   displayResetOnBeat();
}

// Update the type of clock
void UpdateClockType(const int8_t change) {
  clock_mode += change;
  if(clock_mode > 6) {
    clock_mode = 6;
  }
  else if (clock_mode < 0)
  {
    clock_mode = 0;
  }
  displayClockType();
}

void displayppqn() {
  setDisplayValueInt(ppqn);
}

void displayResetOnBeat() {
  setDisplayValueInt(resetOnBeat);
}

void displayClockType() {
  tm.display(clockType[clock_mode]);
}

void setDisplayValueInt(int value) {
  byte offset = 1;
  if(value < 10) {
    offset++;
  }
  if(value < 100) {
    offset++;
  }

  tm.display(value, false, false, offset);
}

// Display BPM based on current clock state
void displayBPMBasedOnStateClock() {
  if(clock_mode == MODE_CLOCK) {
    displayBPMBasedOnStateClockOuter();
  } else {
    displayBPMBasedOnStateClockInternal();
  }
}

void displayBPMBasedOnStateClockOuter() {
  tm.changeBrightness(brightnessOuterClock);
  tm.display(displayOuterClockState[displayOuterClockIndex]);
  displayOuterClockIndex++;
  if(displayOuterClockIndex == 4){
    displayOuterClockIndex = 0;
  }
}

void displayBPMBasedOnStateClockInternal(){

  switch(clock_status) {
     case CLOCK_STOP: // Stop
      tm.changeBrightness(brightnessStop);
      break;
     case CLOCK_PLAY: // Start
      tm.changeBrightness(brightnessStart);
      break;
     case CLOCK_PAUSE: // Pause
      tm.changeBrightness(brightnessPause);
      break;
    }
    setDisplayValueInt(bpm);
}

// Clock comes from internal
void ClockPulseInternal(uint32_t tick) {
  switch(clock_mode) {
    case MODE_CLOCK: // Internal
      if (clock_status == CLOCK_PLAY) {
        ClockPulse();
      }
      break;
    case MODE_DIVIDE: // Calculated clock
      ClockPulse();
      break;
    case MODE_RANDOM: // Random
      if (clock_status == CLOCK_PLAY) {
        ClockPulseRandom();
      }
      break;
    case MODE_SEQUENCER: // Count
      if (clock_status == CL) {
        ClockPulseCount();
      }
      break;
    case 5: // Divider Internal
      if (clock_status == 1) {
        ClockPulseDivider();
      }
      break;
  }  
    
  // DisplayTimer is updated (in loop not)
  if (displayTimer < millis()) {
     displayMenuItem();
  }
}

// Clock pulse comes from outside
void ClockPulseOuter() {
  switch(clock_mode) {
  case 1: // Outer - External
    ClockPulse();
    displayMenuItem();
    break;
  case 6: // Outer divider
    ClockPulseDivider();
    displayMenuItem();
    break;
  }
}

// Clock pulse comes from outside will calculate avarge bpm.
void ClockPulseCalculate() {

  long periode;
   
  if(clock_last_time == 0) {
    clock_last_time = clock_current_time;
    clock_readings++;
  } else {
    periode = clock_current_time - clock_last_time;
    if(periode >= clock_period_timeout){
      clock_last_time = clock_current_time;
      clock_readings = 1;
      clock_current_reading = 0;
    } else {
      clock_periods[clock_current_reading] = periode;
      clock_last_time = clock_current_time;
      clock_current_reading++;
      if(clock_current_reading == 8) {
        clock_current_reading = 0;
      }
      clock_readings++;
    }
  }
  if(clock_readings >= 8) {
    calculateClock();
    clock_status = 1;
  }
}

void calculateClock() {
  long total = 0;
  long avg;
  long bpmtemp;
  
  for (int i = 0; i < 8; i++) {
    total = total + clock_periods[i];
  }
  avg = total /8L;
  bpmtemp = (6000000L / avg); 
  bpm = (int)bpmtemp/100;
  uClock.setTempo(bpm);
}

// send a random clock value out.
void ClockPulseRandom() {
  outputClock(random(0, 256));
  trigger_reset = millis() + 10;;
}

// send a counter clock value out.
void ClockPulseCount() {
  outputClock(clock_counter);
  trigger_reset = millis() + 10;;
  clock_counter++;
}


// send a counter clock value out.
void ClockPulseDivider() {
  //loop dividers and counters
  for (int i = 0; i < 8; i++) {
    dividerCounter[i]++;
    // if counter and divider are equal
    if(dividerCounter[i] == divider[i]) {
      dividerCounter[i] = 0; // counter back to 0
      bitSet(output_bits_dividers, i); // set the bit to true in the output
    }
  }
 
  outputClock(output_bits_dividers);
  trigger_reset = millis() + 10;;
  output_bits_dividers = 0b00000000; // reset bits to 0
}

void resetDividers() {
  for (int i = 0; i < 8; i++) {
    dividerCounter[i] = 0;
  }
}

// 
void ClockPulse() {
  static bool blinky;
  beatCounter++;
  if ((beatCounter % ppqn) == 0){  
    blinky = !blinky;
    tm.setDp(blinky ? 8 : 0);
  } else {
    blinky = false;
    tm.setDp(0);
  }
  if(clock_mode == MODE_CLOCK){
  if(beatCounter < (resetOnBeat*ppqn) ) {
    outputClock(output_bits_clocks);
  } else {
     outputClock(output_bits_resets + output_bits_clocks);
     beatCounter = 0;
  }
  }
}

void sendResetOut() {
  beatCounter = 0;
  outputClock(output_bits_resets);
  trigger_reset = millis() + 10;;
}

void output_clock_beat (uint32_t tick, uint8_t track){
  if (clock_mode == MODE_BEAT){
    outputClock(output_bits_clocks);
  }
}

void displayMenuItem() {
  switch(menuItem) {
    case MODE_CLOCK:     
      displayBPMBasedOnStateClock();
      break;
    case MODE_BEAT:
      displayBPMBasedOnStateClock();
      break;
    case 2:
      displayClockType();
      break;
    case 3:
      displayppqn(); 
      break;
    case 4:
      displayResetOnBeat();
      break;
  }
}

// Output the clock/reset
void outputClock(byte pins)
{
   digitalWrite(outputLatchPin, LOW);
   shiftOut(outputDataPin, outputClockPin, LSBFIRST, pins);
   digitalWrite(outputLatchPin, HIGH);
   trigger_reset = millis() + 10;
}

// Stop the clock
void stopTrigger() {
  switch(clock_mode) {
    case 0: // Internal
      displayStop();
      clock_status = 0;
      beatCounter = 0;
      sendResetOut();
      break;
    case 3: // Random
      displayStop();
      clock_status = 0;
      beatCounter = 0;
      sendResetOut();
      break;
    case 4: // Counter
      displayStop();
      clock_status = 0;
      beatCounter = 0;
      sendResetOut();
      break;
    case 5: // Internal Divider
      displayStop();
      clock_status = 0;
      sendResetOut();
      resetDividers();
      break;
  }
}

// Pause the clock
void pauseTrigger() {
  clock_current_time = millis();
  switch(clock_mode) {
    case 0: // Internal
       displayPauseOrPlaySetclock_status();
       break;
    case 1: // Outer Clock
       ClockPulseOuter();
       break;
    case 2: // Calculate Clock
       ClockPulseCalculate();
       break;
    case 3: // Random
       displayPauseOrPlaySetclock_status(); 
       break;
    case 4: // Counter
       displayPauseOrPlaySetclock_status(); 
       break;
    case 5: // Internal Divider
       displayPauseOrPlaySetclock_status(); 
       break;
    case 6: // Outer Divider
       ClockPulseDivider(); 
       break;
  }  
}

void displayStop() {
  tm.display("STOP");
  displayTimer = millis() + displayTimeOut;
}

void displayPauseOrPlaySetclock_status(){
  if(clock_status == 1){ 
    clock_status = 2;
    tm.changeBrightness(brightnessPause);
    tm.display("PAUS");
    tm.setDp(0);
  } else {
    clock_status = 1;
    tm.changeBrightness(brightnessStart);
    tm.display("PLAY");
  }
  displayTimer = millis() + displayTimeOut;
}
*/