#ifndef CONSTANTS_TEXT_H_INCLUDED
#define CONSTANTS_TEXT_H_INCLUDED

/* Character sets, empty text and error buffers. */

#define BLANK_CHARACTERS " \t"
#define DECIMAL_DIGITS "0123456789"
#define TARGET_CHARACTERS "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.:_-"
/* Inside the brackets of an irtt "[address]:port" target. */
#define TARGET_IPV6_CHARACTERS "0123456789ABCDEFabcdef:."
#define EMPTY_STRING ""

/* Room for an error message. */
#define ERROR_SIZE 256U

#endif
