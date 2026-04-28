

#ifndef PIN_LED
  #ifdef LED_BUILTIN
    #ifdef LED_BUILTIN_TX
      #define PIN_LED LED_BUILTIN_TX
    #else
      #define PIN_LED LED_BUILTIN
    #endif
  #endif
#endif

#if defined(ARDUINO_AVR_PRO)

#elif defined(ARDUINO_AVR_LEONARDO)
// pins for the Trigger in / Buttons
#define PIN_INT_START 3 // Start trigger pin
#define PIN_INT_STOP  2 // Stop trigger pin

#ifndef NL_DISPLAY
#define NL_DISPLAY
 
#define PIN_DISP_CLOCK 10
#define PIN_DISP_DATA  16
#endif


#ifndef NL_PINS_SHIFT
#define NL_PINS_SHIFT
// 595 output pins 
#define PIN_SR_LATCH  5
#define PIN_SR_CLOCK  6
#define PIN_SR_DATA   4  

#endif

// Rotary Encoder Inputs pins
#define PIN_ENC_B 9
#define PIN_ENC_A 8
#define PIN_ENC_S 7

#endif