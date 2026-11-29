#include <Arduino.h>
/* Silver Dollar Game - ported to ATtiny1614 / ATtiny1604 (megaTinyCore)

   Original: David Johnson-Davies - www.technoblogy.com - 8th December 2023
   http://www.technoblogy.com/show?4KA5
   Original licensed under CC BY 4.0: http://creativecommons.org/licenses/by/4.0/
   Modified: the hardware-specific code (ports, timers, sleep, buttons, sound)
   has been rewritten for the ATtiny1614/1604. The game logic is unchanged.

   Arduino IDE settings (megaTinyCore):
     Chip:               ATtiny1614 (or ATtiny1604)
     Clock:              5 MHz internal  (guaranteed down to 1.8V, fine for 2 x AA)
     millis()/micros():  Disabled        (TCB0 is used for the 1kHz tick)
     BOD:                Disabled        (run Burn Bootloader once to set fuses)
     Programmer:         your UPDI programmer

   Pin allocation. Each signal sits on the same-numbered package pin as on the
   original ATtiny84 DIP-14 board, except that LED line 3 and the programming
   pad swap places (PA0 must stay UPDI):

     Pin  1  VDD
     Pin  2  PA4   S1
     Pin  3  PA5   S2
     Pin  4  PA6   LED line 3 (via R4)
     Pin  5  PA7   S3
     Pin  6  PB3   S5
     Pin  7  PB2   Go
     Pin  8  PB1   Speaker (TCA0 WO1)
     Pin  9  PB0   S4
     Pin 10  PA0   UPDI programming pad - nothing else on this net
     Pin 11  PA1   LED line 2 (via R3)
     Pin 12  PA2   LED line 1 (via R2)
     Pin 13  PA3   LED line 0 (via R1)
     Pin 14  GND
*/

#include <avr/sleep.h>

// predeclare functions
void Delay (int count);

// Constants

const int Dollars = 5;                          // Number of dollars
const int SleepTimeout = 30 * 1000;             // In milliseconds ie 30 seconds

// LED lines 0-3 are all on PORTA
const uint8_t LinePin[4] = { PIN3_bm, PIN2_bm, PIN1_bm, PIN6_bm };
const uint8_t LEDMask = PIN1_bm | PIN2_bm | PIN3_bm | PIN6_bm;
const uint8_t GoBit = PIN2_bm;                  // Go is PB2
const uint8_t SpeakerBit = PIN1_bm;             // Speaker is PB1

// Global variables
volatile int Timer;                             // Delay timer, in ms
volatile int Timeout;                           // Sleep timer, in ms

uint8_t LED[4][4] = {{  0, 10, 11, 12 },
                     {  9,  0,  7,  8 },
                     {  5,  6,  0,  4 },
                     {  2,  1,  3,  0 }};

uint8_t Dollar[Dollars+1];                      // Positions of the dollars on the track
int LEDs = 0b101010101010;                      // Each bit corresponds to one LED
uint8_t Flash = 0;                              // Flash LED at this position

// Buttons ********************************************** 

void SetupButtons () {
  PORTA.PIN4CTRL = PORT_PULLUPEN_bm;            // S1
  PORTA.PIN5CTRL = PORT_PULLUPEN_bm;            // S2
  PORTA.PIN7CTRL = PORT_PULLUPEN_bm;            // S3
  PORTB.PIN0CTRL = PORT_PULLUPEN_bm;            // S4
  PORTB.PIN3CTRL = PORT_PULLUPEN_bm;            // S5
  PORTB.PIN2CTRL = PORT_PULLUPEN_bm;            // Go
}

// Returns S1..S5 in bits 0 to 4; a pressed button reads as 0
uint8_t ReadButtons () {
  uint8_t a = PORTA.IN, b = PORTB.IN;
  return ((a >> 4) & 0x03)                      // S1 (PA4), S2 (PA5) -> bits 0,1
       | ((a >> 5) & 0x04)                      // S3 (PA7) -> bit 2
       | ((b & 0x01) << 3)                      // S4 (PB0) -> bit 3
       | ((b & 0x08) << 1);                     // S5 (PB3) -> bit 4
}

bool GoPressed () {
  if (PORTB.IN & GoBit) return 0;
  while (!(PORTB.IN & GoBit));
  Delay(100);
  return 1;
}

// Returns button number 1 to 5, or 0 if no button.
int CheckButton () {
  uint8_t bits = ReadButtons();
  if (bits == 0x1F) return 0;                   // No button pressed
  int i;
  for (i=1; i<=5; i++) {
    if ((bits & 1) == 0) break;
    bits = bits >> 1;
  }
  while (ReadButtons() != 0x1F);
  Delay(100);
  return i;
}

// Display multiplexer **********************************************

// Set up Timer/Counter B0 to give a 1kHz periodic interrupt
void SetupDisplay () {
  TCB0.CTRLA = 0;
  TCB0.CTRLB = TCB_CNTMODE_INT_gc;              // Periodic interrupt mode
  TCB0.CCMP = F_CPU/2000 - 1;                   // CLK_PER/2, so 1ms
  TCB0.CTRLA = TCB_CLKSEL_CLKDIV2_gc | TCB_ENABLE_bm;
}

void DisplayOn () {
  TCB0.INTFLAGS = TCB_CAPT_bm;
  TCB0.INTCTRL = TCB_CAPT_bm;                   // Enable interrupt
}

void DisplayOff () {
  TCB0.INTCTRL = 0;                             // Disable interrupt
  PORTA.DIRCLR = LEDMask;                       // Blank display - all inputs
}
  
void DisplayNextRow() {
  static uint8_t Cycle;
  uint8_t row = Cycle++ & 0x03;
  uint8_t bits = 0;                             // PORTA pin mask of lit columns
  for (int col=0; col<4; col++) {
    int led = LED[row][col];
    if ((Flash == led) && ((Cycle & 0x80) == 0)) led = 0;
    if (led != 0) {
      uint8_t bit = LEDs>>(led-1) & 1;
      if (bit) bits = bits | LinePin[col];
    }
  }
  PORTA.DIRCLR = LEDMask;                       // All LED lines high-impedance
  PORTA.OUTCLR = LEDMask;
  PORTA.OUTSET = bits;                          // Active columns high
  PORTA.DIRSET = LinePin[row] | bits;           // Row and active columns outputs
}

// Timer/Counter B0 interrupt - multiplexes display and counts ticks
ISR(TCB0_INT_vect) {
  TCB0.INTFLAGS = TCB_CAPT_bm;
  DisplayNextRow();
  Timer--;
  Timeout--;
}

// Delay in millis
void Delay (int count) {
  cli(); Timer = count; sei();
  int now;
  do {
    cli(); now = Timer; sei();
  } while (now > 0);
}

// Sound effects **********************************************

// TCA0 in single-slope PWM mode at 50% duty: f = F_CPU / (16 * (PER+1))
#define N(hz) ((F_CPU/16UL + (hz)/2) / (hz))

//                  C        C#       D        D#       E        F
uint16_t Scale[] = {N(523),  N(554),  N(587),  N(622),  N(659),  N(698),
//                  F#       G        G#       A        A#       B
                    N(740),  N(784),  N(831),  N(880),  N(932),  N(988)};

void SetupSpeaker () {
  // megaTinyCore leaves TCA0 in split mode for PWM; switch it to normal mode
  TCA0.SPLIT.CTRLA = 0;
  TCA0.SPLIT.CTRLESET = TCA_SPLIT_CMD_RESET_gc | 0x03;
  TCA0.SINGLE.CTRLD = 0;
  PORTB.DIRSET = SpeakerBit;                    // Make output (low when silent)
  TCA0.SINGLE.CTRLB = TCA_SINGLE_WGMODE_SINGLESLOPE_gc;  // Waveform output disabled
  TCA0.SINGLE.CTRLA = TCA_SINGLE_CLKSEL_DIV16_gc | TCA_SINGLE_ENABLE_bm;
}

void PlayNote (int note, int millis) {
  uint16_t n = Scale[note];
  TCA0.SINGLE.CNT = 0;                          // Avoid counting up to a lower PER
  TCA0.SINGLE.PER = n - 1;
  TCA0.SINGLE.CMP1 = n / 2;                     // 50% duty square wave on WO1 (PB1)
  TCA0.SINGLE.CTRLB = TCA_SINGLE_WGMODE_SINGLESLOPE_gc | TCA_SINGLE_CMP1EN_bm;
  Delay(millis);
  TCA0.SINGLE.CTRLB = TCA_SINGLE_WGMODE_SINGLESLOPE_gc;
}

void Beep () { PlayNote(9,200); }

void Click () { PlayNote(11, 20); }

void Celebrate () {
  PlayNote(4, 250); PlayNote(5, 250);
  PlayNote(7, 250); PlayNote(9, 250); PlayNote(11, 750); 
}

void Comiserate () {
  PlayNote(11, 250); PlayNote(9, 250);
  PlayNote(7, 250); PlayNote(5, 250); PlayNote(4, 750); 
}

// Silver Dollar Game **********************************************

uint16_t PseudoRandom () {
  static uint16_t RandomSeed = 1;
  uint16_t temp = RandomSeed & 1;
  RandomSeed = RandomSeed >> 1;
  if (temp == 1) RandomSeed = RandomSeed ^ 0xD34;
  return RandomSeed;
}

int PopCount(uint16_t x) {
  x = (x & 0x5555) + ((x>>1) & 0x5555);
  x = (x & 0x3333) + ((x>>2) & 0x3333);
  x = (x & 0x0f0f) + ((x>>4) & 0x0f0f);
  return (x & 0x00ff) + (x>>8);
}

void UpdatePosition () {
  LEDs = 0;
  for (int i=0; i<Dollars; i++) {
    LEDs = LEDs | 1<<(Dollar[i]-1);
  }
}

uint8_t NimSum () {
  uint8_t sum = 0;
  for (int i=1; i<=Dollars; i=i+2) {
    sum = sum ^ (Dollar[i-1] - Dollar[i] - 1);
  }
  return sum;
}

void RandomPosition () {
  int pos;
  do {
    pos = PseudoRandom();
  } while (pos >> 10 == 0 || PopCount(pos) != Dollars);
  // Convert to dollar positions
  int dol = 0;
  for (int i=12; i>0; i--) {
    if (pos>>(i-1) & 1 == 1) Dollar[dol++] = i;
  }
}

void RandomPossiblePosition () {
  do {
    RandomPosition();
  } while (NimSum() == 0);
  UpdatePosition();
}

bool CanMove (int i) {
  return (Dollar[i-1] - Dollar[i] - 1) > 0;
}

void MoveButton (int button) {
  Flash = 0;
  Dollar[button-1]--;
  UpdatePosition();
  Click();
  Flash = Dollar[button-1];
}

int FindBestMove () {
  int allmoves = 0, wins = 0, windollar = 0, winmove = 0, anydollar = 0, anymove = 0;
  for (int i=1; i<=Dollars; i++) {              // For each dollar
    int moves = Dollar[i-1] - Dollar[i] - 1;
    int start = Dollar[i-1];
    for (int m=1; m<=moves; m++) {
      Dollar[i-1] = start - m;
      allmoves++;
      if ((PseudoRandom() % allmoves) == 0) { anydollar = i; anymove = m; }
      if (NimSum() == 0) {
        wins++;
        if ((PseudoRandom() % wins) == 0) { windollar = i; winmove = m; }
      }
    }
    Dollar[i-1] = start;
  }
  if (wins > 0) return windollar<<8 | winmove;
  else return anydollar<<8 | anymove;
}

void ComputerMove () {
  // Count all zero-sum moves
  int found= FindBestMove();
  int dollar = found >> 8;
  int moves = found & 0xFF;
  // Wait
  Delay(1000);
  // Flash dollar
  Flash = Dollar[dollar-1];
  for (int i=0; i<moves; i++) {
    Delay(500);
    Dollar[dollar-1]--;
    UpdatePosition();
    Click();
    Flash = Dollar[dollar-1];
  }
  Flash = 0;
  Delay(500);
}

bool WinPosition () {
  int cell = Dollars;
  for (int i=1; i<=Dollars; i++) {              // For each dollar
   if (Dollar[i-1] != cell) return false;
   cell--;
  }
  return true;
}

// Sleep **********************************************

void Sleep () {
  DisplayOff();                                 // Display off
  cli();
  PORTB.PIN2CTRL = PORT_PULLUPEN_bm | PORT_ISC_LEVEL_gc;  // Low level on Go wakes us
  sleep_enable();
  sei();                                        // Takes effect after the next instruction,
  sleep_cpu();                                  // so a press just before sleeping isn't missed
  // Continue here after interrupt
  sleep_disable();
  DisplayOn();
  while (!(PORTB.IN & GoBit));                  // Wait for Go to be released
  Delay(100);
}

// Port B interrupt - for waking from sleep
ISR(PORTB_PORT_vect) {
  PORTB.INTFLAGS = GoBit;
  PORTB.PIN2CTRL = PORT_PULLUPEN_bm;            // Disable the level interrupt again
}

void ResetTimeout () { cli(); Timeout = SleepTimeout; sei(); }

void MaybeSleep () {
  cli(); int now = Timeout; sei();
  if (now > 0) return;
  Sleep();
  // Come here when wake up
  ResetTimeout();
}

void Cylon () {
  int i = 0;
  ResetTimeout();
  do {
    // Cylon effect and set random start
    LEDs = 1<<(11-i) | 1<<i;
    PseudoRandom();
    Delay(100);
    i = (i + 1) % 12;
    MaybeSleep();
  } while (!GoPressed());
}

// Setup **********************************************

void setup () {
  SetupDisplay();
  SetupButtons();
  SetupSpeaker();
  DisplayOn();
  // Disable what we don't need to save power
  ADC0.CTRLA = 0;                               // Disable ADC
  set_sleep_mode(SLEEP_MODE_PWR_DOWN);
}

void loop () {
  bool playerwon = false, computerwon = false;
  // Wait for Go
  Cylon();
  // Choose position
  RandomPossiblePosition();
  // Next round
  do {
    int last = 0; bool moved = false, pressedgo = false;
    // Player move
    ResetTimeout();
    do {
      bool go = GoPressed();
      int button = CheckButton();
      if (go) {
        ResetTimeout();
        if (moved) {
          Flash = 0;
          pressedgo = true;
        } else Beep();                          // Haven't moved yet
      } else if (button != 0) {
        ResetTimeout();
        if ((last == 0 || last == button) && CanMove(button)) {
          MoveButton(button);
          moved = true;
          last = button;
        } else Beep();                          // Illegal button or can't move
      }
      MaybeSleep();
    } while (!pressedgo);                       // Drop through after wake
    // Has player won?
    if (WinPosition()) {
      playerwon = true;
      Celebrate();
    } else {
      ComputerMove();
      if (WinPosition()) {
        computerwon = true;
        Comiserate();
      }
    }
  } while (!(playerwon || computerwon));
}
