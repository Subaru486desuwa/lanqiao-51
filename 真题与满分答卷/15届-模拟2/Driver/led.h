#ifndef __LED_H__
#define __LED_H__

#include <STC15F2K60S2.H>

/* ucLed[0]~ucLed[7] 对应 L1~L8，1 = 点亮。只在 1ms 定时器中断里调用 */
void Led_Disp(unsigned char *ucLed);

/* 继电器/电机/蜂鸣器共用 Y5 锁存器，必须保存其它位的状态；只在主循环里调用 */
void Device_Ctrl(unsigned char mask, bit enable);

#define Relay(x)  Device_Ctrl(0x10, (x))   /* 继电器 P04 */
#define Motor(x)  Device_Ctrl(0x20, (x))   /* 电机   P05 */
#define Beep(x)   Device_Ctrl(0x40, (x))   /* 蜂鸣器 P06 */

#endif
