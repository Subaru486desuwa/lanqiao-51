#ifndef __INTRINS_H__
#define __INTRINS_H__
#define _nop_() ((void)0)
unsigned char _crol_(unsigned char c, unsigned char b);
unsigned char _cror_(unsigned char c, unsigned char b);
unsigned int _irol_(unsigned int c, unsigned char b);
unsigned int _iror_(unsigned int c, unsigned char b);
#endif
