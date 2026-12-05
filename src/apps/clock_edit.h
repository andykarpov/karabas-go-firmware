#pragma once

// The editing of the clock of Setup RTC (app_rtc): the date and the time in masked fields, writing
// the RTC and the message of the last action. The screen only lays it out, moves its focus and maps
// its keys onto it.

#include <stdbool.h>
#include <stdint.h>
#include "masked_input.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { CE_DATE, CE_TIME, CE_NO_FIELD };                      // the fields
enum { CE_MSG_NONE, CE_MSG_OK, CE_MSG_ERROR };  // the kinds of message

// the fields from the RTC, no message
void ce_open(void);

kg_field_t *ce_field(uint8_t f);
// the fields not edited take the RTC as it runs (the cursor stays)
void ce_follow_rtc(void);
// the fields forget their edits (they follow the RTC again)
void ce_forget_edits(void);
// a digit typed into field f; true when the field is full (the focus may move on)
bool ce_type(uint8_t f, char digit);
// the digit under the cursor of field f one up / down (a joystick or the wheel has no digits)
void ce_turn(uint8_t f, int d);

// writes the fields to the RTC: false and the message on an error; *bad is
// the invalid field then, CE_NO_FIELD for another error
bool ce_set_clock(uint8_t *bad);
// the timeout of an OK message; true if the screen should redraw
bool ce_tick(void);

// the message and its kind (CE_MSG_*); NULL if none
const char *ce_message(uint8_t *kind);
void ce_clear_message(void);

// the digit of a key, 0 if it is not a digit key
char ce_key_digit(uint8_t key);

#ifdef __cplusplus
}
#endif
