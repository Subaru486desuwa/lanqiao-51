#include "led.h"

/* ---------------- LED（Y4） ---------------- */
idata unsigned char Led_State     = 0x00;
idata unsigned char Led_State_Old = 0xff;   /* 初值不同 -> 第一次一定会写入 */

void Led_Disp(unsigned char *ucLed)
{
	unsigned char i;

	Led_State = 0x00;
	for (i = 0; i < 8; i++)
	{
		if (ucLed[i])
			Led_State |= (0x01 << i);
	}

	if (Led_State != Led_State_Old)      /* 只在状态变化时写锁存器 */
	{
		P0 = ~Led_State;                 /* 低电平点亮 */
		P2 &= 0x1f; P2 |= 0x80; P2 &= 0x1f;
		Led_State_Old = Led_State;
	}
}

/* ---------------- 继电器 / 电机 / 蜂鸣器（Y5） ----------------
 * 本题改动：P05（MOTOR）要输出 1kHz PWM，只能在定时器中断里翻转，
 * 所以 Y5 锁存器改为“只在中断里刷新”：主循环只改状态变量，由定时器 2 中断统一写锁存器。
 * （原 Device_Ctrl 是主循环版本，若同时在中断和主循环里调用会互相打断，故本题不用）
 */
idata unsigned char Dev_State_Old = 0xff;

/* state：bit4 继电器 P04，bit5 电机/PWM P05，bit6 蜂鸣器 P06；只在定时器中断里调用 */
void Device_Disp(unsigned char state)
{
	if (state != Dev_State_Old)          /* 只在状态变化时写锁存器 */
	{
		P0 = state;
		P2 &= 0x1f; P2 |= 0xa0; P2 &= 0x1f;
		Dev_State_Old = state;
	}
}
