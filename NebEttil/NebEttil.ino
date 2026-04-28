/* 
 *  Neb Elttil
 *  
 *  A master clock for eurorack systems
 *  Originally By: Quinie.nl
 *  Modified heavily by: tradiuz
 */

//  Add pin override #defines before mcu_specific.h
// Example:
// #define PIN_DISPLAY 10

#define DEBUG

#include "mcu_specific.h"

#include <Arduino.h>

// uClock handles the timer functions
#include <uClock.h>  

// TM1637 need for screen functions
#include <TM1637.h>
#define TM1637_DISPLAY // Display

// Handle knobby functions
#include <RotaryEncoder.h>


// EEPROM to store settings between power cycles
#include <EEPROM.h>

#define EE_CONFIG     0
#define EE_MODE       1
#define EE_RESET_BEAT 3
#define EE_BPM        16
#define EE_PPQN       32
#define EE_SOURCE     64
#define EE_SEQUENCE   512

#define EE_VALID 13  // change to wipe memory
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


struct output {
  byte id;
  byte reg;
  byte mode;
  bool active;
  uint32_t clear_time;
};

output output_one;

uint32_t trigger_clear;

bool clock_source = 0; // 0 - internal, 1 - external 

String source[] = {"Int ", "E cl"};

float bpm = 120;  // Default BPM value 
float maxBPM = 300;


umodular::clock::uClockClass::PPQNResolution ppqn = uClock.PPQN_24; // Pulse per beat

const umodular::clock::uClockClass::PPQNResolution ppqn_valid[] = { 
  uClock.PPQN_1, 
  uClock.PPQN_2, 
  uClock.PPQN_4, 
  uClock.PPQN_8, 
  uClock.PPQN_12, 
  uClock.PPQN_24, 
  uClock.PPQN_48, 
  uClock.PPQN_96
  };


const uint8_t PPQN_IDX = sizeof(ppqn_valid) / sizeof(umodular::clock::uClockClass::PPQNResolution);

byte ppqn_index = 0;

const uint8_t track_system = 0;


// View definitions
#define VIEW_BPM       1
#define VIEW_TYPE      2
#define VIEW_PPQN      4
#define VIEW_RESET     8
#define VIEW_SOURCE    16
#define VIEW_SEQUENCER 32
#define VIEW_CHANCE    64


// Mode definitions
#define MODE_CLOCK     1
#define MODE_BEAT      2
#define MODE_SEQUENCER 3
#define MODE_DIVIDER   4
#define MODE_RANDOM    5



struct neb {
    byte id;
    String name;
    byte outputs;
    byte resets;
    byte views;
    neb(
      byte id, 
      String name, 
      byte outputs, 
      byte resets, 
      byte views
      ): 
        id(id), 
        name(name), 
        outputs(outputs), 
        resets(resets), 
        views(views) 
        {}
} ;


neb mode[] =  {
  neb(MODE_CLOCK,     "CLOC", 0b11001100, 0b00110011, 0b00011111),
  neb(MODE_BEAT,      "BEAT", 0b11001100, 0b00110011, 0b00011011),
  neb(MODE_SEQUENCER, "SECN", 0b11001100, 0b00110011, 0b00111011),
  neb(MODE_DIVIDER,   "dudr", 0b11001100, 0b00110011, 0b00011011),
  neb(MODE_RANDOM,    "RAND", 0b11001100, 0b00110011, 0b01011011)
};

const uint8_t MODE_IDX = sizeof(mode) / sizeof(neb);

byte clock_mode = MODE_CLOCK; // current clock type

neb mode_current = mode[clock_mode];

byte reset_beat = 16;

#define MAX_RESET 64


bool sequence[] = {
  1, 1, 1, 1,
  1, 0, 0, 0,
  1, 0, 1, 0,
  1, 0, 0, 1,
  
  0, 0, 0, 0,
  0, 0, 0, 0,
  0, 0, 0, 0,
  0, 0, 0, 0,

  0, 0, 0, 0,
  0, 0, 0, 0,
  0, 0, 0, 0,
  0, 0, 0, 0,

  0, 0, 0, 0,
  0, 0, 0, 0,
  0, 0, 0, 0,
  0, 0, 0, 0
};

byte rand_chance = 50;

// Current view
byte view = VIEW_BPM;

byte cursor = 0;

TM1637 tm(PIN_DISP_CLOCK, PIN_DISP_DATA);

uint32_t display_timeout = millis();

// Setup inputs
#define DEBOUNCE_MS 50
volatile uint32_t knob_db;
volatile bool knob_armed = false;

RotaryEncoder *knob = nullptr;

void check_knob(){
  static bool status = digitalRead(PIN_ENC_S);
  if (!knob_armed && status){
    knob_db = millis();
    knob_armed = true;
  } else if (knob_armed && !status){
    knob_armed = false;
    knob_db = millis();
  }
}

void check_position(){
  knob->tick();
}


byte limit_range_byte(byte input, byte min = 0, byte max = 255){
  if (input >= min && input <= max ) {
    return input;
  } else if (input > max) {
    return max;
  } else {
    return min;
  }
}

byte limit_range_float(float input, float min = 0, float max = 255){
  if (input >= min && input <= max ) {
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
    EEPROM.put(EE_SOURCE, clock_source);

    EEPROM.put(EE_SEQUENCE, sequence);

    lastUpdate = millis();
  }
}

void initEEPROM(){
  float _bpm;
  byte _clock_mode, _ppqn, _reset_beat;
  
  if (EEPROM[0] != EE_VALID) { 
    update_eeprom();
  } 
  
  EEPROM.get(EE_BPM,_bpm);
  EEPROM.get(EE_MODE,_clock_mode);
  EEPROM.get(EE_PPQN,_ppqn);
  EEPROM.get(EE_RESET_BEAT,_reset_beat);
  EEPROM.get(EE_SEQUENCE, sequence);
  EEPROM.get(EE_SOURCE, clock_source);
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

#ifdef DEBUG
  Serial.begin(9600);
  Serial.println("Booting up!");
#endif
  initEEPROM();

  uClock.setOutputPPQN(ppqn);
  uClock.setTempo(bpm);
  uClock.setOnOutputPPQN(output_clock_pulse);
  uClock.setOnSync(uClock.PPQN_1,output_clock_beat);
  uClock.setClockMode(clock_mode ? uClock.EXTERNAL_CLOCK : uClock.INTERNAL_CLOCK);
  uClock.setOnClockStart(clock_start);
  uClock.setOnClockPause(clock_pause);
  uClock.setOnClockStop(clock_stop);
  
  uClock.init();

  // Set all the pins of 74HC595 as OUTPUT
  pinMode(PIN_SR_LATCH, OUTPUT);
  pinMode(PIN_SR_DATA, OUTPUT);  
  pinMode(PIN_SR_CLOCK, OUTPUT);
  #ifdef PIN_LED
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, HIGH);
  delay(500);
  digitalWrite(PIN_LED, LOW);
  #endif
  pinMode(PIN_INT_START, INPUT);
  pinMode(PIN_INT_STOP, INPUT);
  pinMode (PIN_ENC_S, INPUT); 
  
  knob = new RotaryEncoder(PIN_ENC_A,PIN_ENC_B,RotaryEncoder::LatchMode::FOUR3);

  // Only works on non-AVR boards, but worth it for RP2040/ESP32/etc
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), check_position, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), check_position, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_S), check_knob, FALLING);

  // works on all platforms, corresponds to the stop and play buttons and CV in.
  attachInterrupt(digitalPinToInterrupt(PIN_INT_STOP), trigger_stop, FALLING );
  attachInterrupt(digitalPinToInterrupt(PIN_INT_START), trigger_play, FALLING );
  //bpm = 100;
  // Start display
  tm.begin();
  tm.setBrightness(5);
  tm.display(" HI ");
  delay(300);
  uClock.start();
  update_display();

#ifdef DEBUG
  Serial.println("Boot complete, main loop begin!");
#endif
}

void loop() {
  knob->tick();
  const uint32_t loop_start = millis();
  check_knob_button(); // Check Rotary Switch
  check_knob_rotation(); // Check Rotary 
  update_eeprom();
  if (display_timeout != 0 && display_timeout < loop_start){
    update_display();
    display_timeout = 0;
  }
  if (trigger_clear != 0 && trigger_clear < loop_start){
    output_clock_data(OUTPUT_CLEAR);
    trigger_clear = 0;
  }
}

void update_display(){ 

#ifdef DEBUG
  Serial.print("View: ");
  Serial.println(view);
#endif
  char buffer[5];
  switch (view){
    case VIEW_BPM:
      sprintf(buffer,"b%02d", (int) bpm);
      tm.display((String) buffer);
      break;
    case VIEW_TYPE:
      tm.display(mode_current.name);
      break;
    case VIEW_PPQN:
      sprintf(buffer,"p %02d", (int) ppqn);
      tm.display((String) buffer);
      break;
    case VIEW_RESET:
      sprintf(buffer,"r %02d", (int) reset_beat);
      tm.display((String) buffer);
      break;
    case VIEW_CHANCE:
      sprintf(buffer,"c %02d", (int) rand_chance);
      tm.display((String) buffer);
      break;
    case VIEW_SEQUENCER:
      sprintf(buffer,"%02d %d", (int) (cursor + 1), sequence[cursor] ? 1 : 0);
      tm.display((String) buffer);
      break;
    case VIEW_SOURCE:
      tm.display(source[clock_source]);
      break;
    default:
      break;  
  }
}

// Make the outputs do something, any pin defined goes high, any not, go low.
void output_clock_data (byte pins){
   digitalWrite(PIN_SR_LATCH, LOW);
   shiftOut(PIN_SR_DATA, PIN_SR_CLOCK, LSBFIRST, pins);
   digitalWrite(PIN_SR_LATCH, HIGH);
}

void output_clock_beat (uint32_t tick){
  static bool blink;
  static uint8_t step = 0;
  

  step = step >= reset_beat ? 0 : step + 1;

  blink = !blink;
  tm.setDp(blink ? 8 : 1);
  #ifdef PIN_LED
  digitalWrite(PIN_LED, blink);
  #endif
  switch (mode_current.id) {
    case MODE_SEQUENCER:
      if (sequence[step]) {
        output_clock_data(mode_current.outputs);
        tm.setDp(blink ? 4 : 2);
      }
      break;
    case MODE_BEAT:
      output_clock_data(mode_current.outputs);
      trigger_clear = millis() + 10;
      break;

    default:
      break;
  }
}


void output_clock_pulse (uint32_t tick){
  switch (mode_current.id){
    case MODE_CLOCK:
      output_clock_data(mode_current.outputs);
      trigger_clear = millis() + 10;
      break;

    default:
      break;
  }
}

void check_knob_button(){

  static bool last_state;
  uint32_t check_ms = millis();
  static bool knob_pressed;
  knob_pressed = digitalRead(PIN_ENC_S);
  
  if (knob_pressed) {
    if(knob_armed && knob_db + DEBOUNCE_MS < check_ms && !last_state){
      knob_db = check_ms +  DEBOUNCE_MS;
      update_view();
    } else {
      check_knob();
    }
  }
  last_state = knob_pressed;
}

void check_knob_rotation(){
  const int8_t dir = (int) knob->getDirection();
  if (dir != 0 ){
    switch(view) {
        case VIEW_BPM:     
          update_bpm(dir);
          break;
        case VIEW_TYPE:
          update_type(dir);
          break;
        case VIEW_PPQN:
          update_ppqn(dir);
          break;
        case VIEW_RESET:
          update_reset(dir);         
          break;
        case VIEW_CHANCE:
          update_chance(dir);         
          break;
        case VIEW_SOURCE:
          update_source(dir);         
          break;
        case VIEW_SEQUENCER:
        #ifdef DEBUG
          Serial.println("Sequencer TBD.");
        #endif
          update_sequencer(dir);         
          break;
        default:
          break;
      }
    }  
}

void clock_start(){
  #ifdef DEBUG
  Serial.println("Starting clock...");
  #endif
}

void clock_pause(){
  #ifdef DEBUG
  Serial.println("Pausing clock...");
  #endif

}

void clock_stop(){
  #ifdef DEBUG
  Serial.println("Stopping clock...");
  #endif

}

void trigger_stop(){
  static uint32_t trigger_last;
   const uint32_t trigger_time = millis();
  if(uClock.clock_state != uClock.STOPED && trigger_last + DEBOUNCE_MS < trigger_time ){
    tm.display("STOP");
    uClock.stop();
    display_timeout = trigger_time + 500;
    trigger_last = trigger_time;
  }
}

void trigger_play(){
  static uint32_t trigger_last;
   const uint32_t trigger_time = millis();
  if (trigger_last + DEBOUNCE_MS < trigger_time){

    if(view != VIEW_SEQUENCER){
      if(uClock.clock_state != uClock.STARTED) {
        tm.display("PLAY");
        uClock.start();
      } else {
        tm.display("PAUS");
        uClock.pause();
      }
      trigger_last = trigger_time;
      display_timeout = trigger_time + 500;
    } else {
      sequence[cursor] = !sequence[cursor];
      update_display();
    }
  }
}

void update_view(){
  view = view >= 128 ? 1 :  view * 2;
  while ((view & mode_current.views) == 0){
    view = view >= 128 ? 1 :  view * 2;
  };
  update_display();
}

void update_bpm(int8_t change){
  bpm += change;
  bpm = limit_range_byte(bpm, 1, MAX_BPM);
  update_display();
}

void update_type(int8_t change){
  mode_current = mode[limit_range_byte(mode_current.id + change, 1, MODE_IDX) - 1];
  #ifdef DEBUG
  Serial.print("mode: ");
  Serial.println(mode_current.name);
  #endif
  update_display();
}

void update_ppqn(int8_t change){
  ppqn_index = limit_range_byte(ppqn_index + change, 0, PPQN_IDX -1);
  ppqn = ppqn_valid[ppqn_index];
  update_display();
}

void update_reset(int8_t change){
  reset_beat = reset_beat + change;
  reset_beat = limit_range_byte(reset_beat, 1, MAX_RESET);
  update_display();
}

void update_chance(int8_t change){
  rand_chance = rand_chance + change;
  rand_chance = limit_range_byte(rand_chance, 1, 100);
  update_display();
}

void update_source(int8_t change){
  clock_source = !clock_source;
  update_display();
}

void update_sequencer(int8_t change){
  cursor = limit_range_byte(cursor + change, 0, reset_beat -1);
  update_display();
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
          UpdateBPM(dir);
          break;
        case 1:
          UpdateClockType(dir);
          break;
        case 2:
          Updateppqn(dir);
          break;
        case 3:
          UpdateResetOnBeat(dir);         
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