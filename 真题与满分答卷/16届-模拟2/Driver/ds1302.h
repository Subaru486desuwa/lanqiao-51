#ifndef __DS1302_H__
#define __DS1302_H__

#include <STC15F2K60S2.H>

/* ucRtc[0]=时 ucRtc[1]=分 ucRtc[2]=秒，十进制（驱动内部做 BCD 转换） */
void Set_Rtc(unsigned char *ucRtc);
void Read_Rtc(unsigned char *ucRtc);

#endif
