/*
 * ============================================================
 *  第十三届蓝桥杯单片机 模拟题（第二套）—— 计数器（EEPROM 保存与回显）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    计数值 0~255：S4 加 1、S5 减 1（到边界停住，仅计数界面有效）；
 *    S8 短按把当前计数值存入 EEPROM，长按超过 2s 计数值清零（仅计数界面有效）；
 *    S9 在计数界面（A）和回显界面（H，显示 EEPROM 中保存的值）之间切换。
 *    DAC：计数值是 5 的倍数（不含 0）时输出 4V，否则 1V。
 *    L1：计数界面点亮；L2：计数值 > EEPROM 保存值时以 0.2s 间隔闪烁。
 *
 *  跳线：J5 = KBD（矩阵键盘，用到 S4 S5 S8 S9）
 *  资源分配：
 *    定时器1 : 1ms 节拍（扫描、减速、长按计时、0.2s 闪烁）
 *    定时器0/2、PCA : 本题未用
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "iic.h"

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;
unsigned int  Key_Press_Time = 0;          /* 按住时间（ms），S8 长短按判断 */

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned char Dac_Slow_Down = 100;         /* 100ms 刷新 DAC（初值 100：上电立即输出） */

/* ======================= 业务数据 ======================= */
bit Seg_Disp_Mode = 0;                     /* 0 计数界面 A  1 回显界面 H */
unsigned char Count = 0;                   /* 当前计数值 0~255 */
unsigned char Count_Save = 0;              /* EEPROM 中保存的计数值 */
bit Save_Flag = 0;                         /* 置 1 后在主循环里写 EEPROM */
idata unsigned char EEPROM_Buf[2] = {0, 0};   /* [0] 计数值 [1] 校验（[0] 取反） */

bit Led_Blink = 0;                         /* 0.2s 翻转一次 */
unsigned char Blink_Count = 0;

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	if (Key_Down)
		Key_Press_Time = 0;

	switch (Key_Down)
	{
	case 4:                                         /* S4：加 1，到 255 停住 */
		if (Seg_Disp_Mode == 0 && Count < 255)
			Count++;
		break;
	case 5:                                         /* S5：减 1，到 0 停住 */
		if (Seg_Disp_Mode == 0 && Count > 0)
			Count--;
		break;
	case 9:                                         /* S9：计数界面 <-> 回显界面 */
		Seg_Disp_Mode = !Seg_Disp_Mode;
		break;
	}

	/* S8：松开时判断长短按（仅计数界面有效） */
	if (Key_Up == 8 && Seg_Disp_Mode == 0)
	{
		if (Key_Press_Time >= 2000)
			Count = 0;                              /* 长按 > 2s：计数清零 */
		else
		{
			Count_Save = Count;                     /* 短按：保存到 EEPROM */
			Save_Flag = 1;
		}
	}
}

/* 只在需要时写 EEPROM（写一次约 5~9ms，不放在每次循环里） */
void Eeprom_Proc(void)
{
	if (!Save_Flag) return;
	Save_Flag = 0;

	EEPROM_Buf[0] = Count_Save;
	EEPROM_Buf[1] = ~Count_Save;
	EEPROM_Write(EEPROM_Buf, 0, 2);
}

/* DAC：100ms 刷新一次。5 的倍数（不含 0）输出 4V（204），否则 1V（51） */
void Dac_Proc(void)
{
	if (Dac_Slow_Down < 100) return;
	Dac_Slow_Down = 0;

	if (Count != 0 && Count % 5 == 0)
		Da_Write(204);
	else
		Da_Write(51);
}

void Seg_Proc(void)
{
	unsigned char i, num;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	if (Seg_Disp_Mode == 0)                         /* A     123 */
	{
		Seg_Buf[0] = SEG_A;
		num = Count;
	}
	else                                            /* H      56 */
	{
		Seg_Buf[0] = SEG_H;
		num = Count_Save;
	}
	Seg_Buf[5] = (num >= 100) ? num / 100 % 10 : SEG_OFF;   /* 高位熄灭 */
	Seg_Buf[6] = (num >= 10) ? num / 10 % 10 : SEG_OFF;
	Seg_Buf[7] = num % 10;
}

void Led_Proc(void)
{
	ucLed[0] = (Seg_Disp_Mode == 0);                        /* L1：计数界面 */
	ucLed[1] = (Count > Count_Save) ? Led_Blink : 0;        /* L2：大于保存值时 0.2s 闪烁 */
}

/* ============================================================ */
void Timer1_Init(void)          /* 1 毫秒@12.000MHz */
{
	AUXR &= 0xBF;               /* 12T */
	TMOD &= 0x0F;               /* 模式 0：16 位自动重装 */
	TL1 = 0x18;
	TH1 = 0xFC;
	TF1 = 0;
	TR1 = 1;
	ET1 = 1;
	EA = 1;
}

void Timer1_Isr(void) interrupt 3
{
	Key_Slow_Down++;
	Seg_Slow_Down++;
	Dac_Slow_Down++;
	if (Key_Old && Key_Press_Time < 60000) Key_Press_Time++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	if (++Blink_Count >= 200)                   /* 0.2s 翻转 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}
}

void main(void)
{
	System_Init();                          /* 第一句：关 LED/蜂鸣器/继电器 */

	EEPROM_Read(EEPROM_Buf, 0, 2);          /* 读保存值，校验不通过（新芯片全 0xFF 等）按 0 处理 */
	if ((unsigned char)~EEPROM_Buf[0] == EEPROM_Buf[1])
		Count_Save = EEPROM_Buf[0];
	else
		Count_Save = 0;

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Eeprom_Proc();
		Dac_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
