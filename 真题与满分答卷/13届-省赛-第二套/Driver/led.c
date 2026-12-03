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

/* ---------------- 继电器 / 电机 / 蜂鸣器（Y5） ---------------- */
idata unsigned char Dev_State     = 0x00;
idata unsigned char Dev_State_Old = 0xff;

void Device_Ctrl(unsigned char mask, bit enable)
{
	if (enable)
		Dev_State |= mask;
	else
		Dev_State &= ~mask;

	if (Dev_State != Dev_State_Old)
	{
		/*
		 * 主循环里操作 P0/P2 时要关中断：否则写到一半被 1ms 中断（数码管/LED 刷新）
		 * 改掉 P0，再锁存进 Y5 就会让继电器乱吸合、蜂鸣器乱叫。
		 */
		EA = 0;
		P0 = Dev_State;
		P2 &= 0x1f; P2 |= 0xa0; P2 &= 0x1f;
		EA = 1;
		Dev_State_Old = Dev_State;
	}
}
