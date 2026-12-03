#include "ultrasound.h"
#include <intrins.h>

sbit US_TX = P1^0;
sbit US_RX = P1^1;

void Delay12us(void)		/* @12.000MHz，STC-Y5（1T）指令集，STC-ISP 生成 */
{
	unsigned char i;

	_nop_();
	_nop_();
	i = 38;
	while (--i);
}

/* 发送 8 个 40kHz 方波 */
void Ut_Wave_Init(void)
{
	unsigned char i;

	EA = 0;                         /* 发波期间关中断，保证频率准确 */
	for (i = 0; i < 8; i++)
	{
		US_TX = 1;
		Delay12us();
		US_TX = 0;
		Delay12us();
	}
	EA = 1;
}

unsigned int Ut_Wave_Time(void)
{
	unsigned int time;

	CMOD = 0x00;                    /* PCA 时钟 = SYSclk/12 */
	CH = 0;
	CL = 0;
	CF = 0;
	Ut_Wave_Init();
	CR = 1;                         /* 开始计时 */
	while ((US_RX == 1) && (CF == 0));   /* 等回波（RX 变低）或溢出（约 65ms） */
	CR = 0;

	if (CF == 0)
	{
		time = ((unsigned int)CH << 8) | CL;
		return time;
	}
	CF = 0;
	return 0;                       /* 超时 */
}

/* 【本题改动】按参数声速计算：cm = us * speed(m/s) / 20000。
 * us 最大 65535、speed 最大 9990，乘积约 6.5e8，必须用 unsigned long，用 unsigned int 会溢出 */
unsigned int Ut_Wave_Data(unsigned int speed)
{
	unsigned int time = Ut_Wave_Time();
	unsigned long dist;

	if (time == 0)
		return ULT_NO_ECHO;
	dist = (unsigned long)time * speed / 20000;
	if (dist > 9999)
		dist = 9999;
	return (unsigned int)dist;
}
