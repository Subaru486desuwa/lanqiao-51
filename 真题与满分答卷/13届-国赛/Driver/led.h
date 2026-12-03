#ifndef __LED_H__
#define __LED_H__

#include <STC15F2K60S2.H>

/* ucLed[0]~ucLed[7] 对应 L1~L8，1 = 点亮。只在 1ms 定时器中断里调用 */
void Led_Disp(unsigned char *ucLed);

/*
 * 本题改动：继电器/电机(PWM)/蜂鸣器共用 Y5 锁存器，P05 要输出 1kHz PWM，
 * 所以改为只在定时器中断里调用 Device_Disp 统一刷新（主循环只改状态变量）。
 */
#define DEV_RELAY  0x10   /* 继电器 P04 */
#define DEV_MOTOR  0x20   /* 电机   P05（本题 PWM 输出脚） */
#define DEV_BEEP   0x40   /* 蜂鸣器 P06 */

void Device_Disp(unsigned char state);

#endif
