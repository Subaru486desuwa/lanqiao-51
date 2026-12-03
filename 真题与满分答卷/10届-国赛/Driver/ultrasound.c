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

unsigned int Ut_Wave_Data(void)
{
	unsigned int time = Ut_Wave_Time();

	if (time == 0)
		return 999;
	return (unsigned int)(time * 0.017);     /* 340m/s：cm = us * 0.034 / 2 */
}
