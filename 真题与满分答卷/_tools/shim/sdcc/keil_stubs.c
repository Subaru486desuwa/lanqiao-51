/* link stubs for Keil library functions missing in SDCC (compile-check only) */
#include <stdarg.h>
int sscanf(const char *s, const char *fmt, ...) { (void)s; (void)fmt; return 0; }
unsigned char _crol_(unsigned char c, unsigned char b) { return (c << b) | (c >> (8 - b)); }
unsigned char _cror_(unsigned char c, unsigned char b) { return (c >> b) | (c << (8 - b)); }
unsigned int _irol_(unsigned int c, unsigned char b) { return (c << b) | (c >> (16 - b)); }
unsigned int _iror_(unsigned int c, unsigned char b) { return (c >> b) | (c << (16 - b)); }
