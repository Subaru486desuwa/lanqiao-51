/*
 * ============================================================
 *  第十五届蓝桥杯单片机 省赛 —— 频率测量与校准（满分答卷）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    1. NE555 测频（1s 闸门），校准后频率 = 测量频率 + 校准值；
 *       校准后频率 < 0 时显示 "LL"。
 *    2. 四个界面：频率 F / 参数（P1 超限参数、P2 校准值）/ 时间 / 回显（HF 最大频率、HA 发生时间）。
 *    3. DAC：<500Hz 输出 1V，500Hz~超限参数之间 1V~5V 线性，>超限参数 5V，"LL" 时 0V。
 *    4. L1：频率界面 0.2s 闪烁；L2：频率 > 超限参数 0.2s 闪烁，"LL" 时常亮。
 *
 *  跳线：J5 = KBD（矩阵键盘，用 S4 S5 S8 S9）；J13 P34 ↔ SIGNAL（NE555）
 *  资源：定时器0 计数器测 NE555；定时器1 1ms 节拍；PCF8591 DAC；DS1302
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "ds1302.h"
#include "iic.h"

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned char Data_Slow_Down = 0;          /* 100ms：读时间、算频率、DAC */

/* ======================= 界面 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 频率 1 参数 2 时间 3 回显 */
unsigned char Para_Index = 0;              /* 参数子界面：0 超限参数 P1，1 校准值 P2 */
unsigned char Echo_Index = 0;              /* 回显子界面：0 频率回显 HF，1 时间回显 HA */

/* ======================= 频率 ======================= */
unsigned int  Time_1s = 0;                 /* 1s 闸门计时（中断） */
unsigned int  Freq_Gate = 0;               /* 中断里写：最近 1s 的脉冲数 */
bit Freq_Update = 0;                       /* 中断置 1：有新的 1s 测量结果 */
unsigned int  Freq_Raw = 0;                /* 主循环里的测量频率副本 */
long Freq = 0;                             /* 校准后频率（可能为负） */

unsigned int  Freq_Limit = 2000;           /* 超限参数 1000~9000，步进 1000 */
int  Freq_Adjust = 0;                      /* 校准值 -900~900，步进 100 */

unsigned int  Freq_Max = 0;                /* 最大频率（校准后） */
idata unsigned char ucRtc[3]     = {23, 59, 55};   /* 时 分 秒（初始时间见题目.md 说明） */
idata unsigned char ucRtc_Max[3] = {0, 0, 0};      /* 最大频率发生时间 */

/* ======================= LED 闪烁 ======================= */
bit Led_Blink = 0;                         /* 0.2s 翻转一次 */
unsigned char Blink_Count = 0;

/* ============================================================
 * 工具：把 num 右对齐显示到 Seg_Buf[7] 往左，高位 0 熄灭（个位始终显示），
 *       最多用到 Seg_Buf[first]；返回最高位所在的位置（负号放它左边一位）
 * ============================================================ */
unsigned char Seg_Show_Num(unsigned long num, unsigned char first)
{
	unsigned char i = 7;

	Seg_Buf[7] = num % 10;
	num /= 10;
	while (num && i > first)
	{
		i--;
		Seg_Buf[i] = num % 10;
		num /= 10;
	}
	return i;
}

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	switch (Key_Down)
	{
	case 4:                                      /* S4 界面：频率→参数→时间→回显→频率 */
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 4;
		Para_Index = 0;                          /* 每次进入参数界面默认 P1 */
		Echo_Index = 0;                          /* 每次进入回显界面默认 HF */
		break;
	case 5:                                      /* S5 选择：只在参数/回显界面有效 */
		if (Seg_Disp_Mode == 1)
			Para_Index ^= 1;
		else if (Seg_Disp_Mode == 3)
			Echo_Index ^= 1;
		break;
	case 8:                                      /* S8 加：只在参数界面有效 */
		if (Seg_Disp_Mode == 1)
		{
			if (Para_Index == 0)
			{
				if (Freq_Limit < 9000) Freq_Limit += 1000;
			}
			else
			{
				if (Freq_Adjust < 900) Freq_Adjust += 100;
			}
		}
		break;
	case 9:                                      /* S9 减：只在参数界面有效 */
		if (Seg_Disp_Mode == 1)
		{
			if (Para_Index == 0)
			{
				if (Freq_Limit > 1000) Freq_Limit -= 1000;
			}
			else
			{
				if (Freq_Adjust > -900) Freq_Adjust -= 100;
			}
		}
		break;
	}
}

/* 计算 DAC 输出（×100 的电压）：<500Hz 1V，500~超限参数 线性 1~5V，>超限参数 5V，LL 0V */
unsigned int Dac_Voltage_100x(void)
{
	if (Freq < 0)
		return 0;
	if (Freq <= 500)
		return 100;
	if (Freq >= Freq_Limit)
		return 500;
	/* V = 1 + 4 * (F - 500) / (P - 500)，P ≥ 1000 不会除 0；先乘后除，用 long 防溢出 */
	return (unsigned int)(100 + 400L * (Freq - 500) / ((long)Freq_Limit - 500));
}

void Data_Proc(void)
{
	unsigned char i;
	unsigned char new_data = 0;

	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	Read_Rtc(ucRtc);

	if (Freq_Update)                             /* 新的 1s 测量结果（此后 1s 内中断不会再写 Freq_Gate，读 2 字节是安全的） */
	{
		Freq_Update = 0;
		Freq_Raw = Freq_Gate;
		new_data = 1;
	}
	Freq = (long)Freq_Raw + Freq_Adjust;         /* 校准值改动后立即反映到显示/LED/DAC */

	/* 每次新测量后，记录校准后的最大频率及发生时间（"LL" 为负，不会被记录） */
	if (new_data && Freq > (long)Freq_Max)
	{
		Freq_Max = (unsigned int)Freq;
		for (i = 0; i < 3; i++)
			ucRtc_Max[i] = ucRtc[i];
	}

	Da_Write((unsigned char)(Dac_Voltage_100x() * 51UL / 100));   /* 5.00V -> 255 */
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int  temp;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                      /* 频率界面：F  12000 / F      LL */
		Seg_Buf[0] = SEG_F;
		if (Freq < 0)
		{
			Seg_Buf[6] = SEG_L;
			Seg_Buf[7] = SEG_L;
		}
		else
			Seg_Show_Num((unsigned long)Freq, 1);
		break;
	case 1:                                      /* 参数界面：P1  2000 / P2  -100 */
		Seg_Buf[0] = SEG_P;
		if (Para_Index == 0)
		{
			Seg_Buf[1] = 1;
			Seg_Show_Num(Freq_Limit, 2);
		}
		else
		{
			Seg_Buf[1] = 2;
			temp = (Freq_Adjust < 0) ? (unsigned int)(-Freq_Adjust) : (unsigned int)Freq_Adjust;
			i = Seg_Show_Num(temp, 3);
			if (Freq_Adjust < 0)                 /* 负号紧挨最高位：-100 -> "P2  -100" */
				Seg_Buf[i - 1] = SEG_LINE;
		}
		break;
	case 2:                                      /* 时间界面：HH-MM-SS */
		Seg_Buf[0] = ucRtc[0] / 10;
		Seg_Buf[1] = ucRtc[0] % 10;
		Seg_Buf[2] = SEG_LINE;
		Seg_Buf[3] = ucRtc[1] / 10;
		Seg_Buf[4] = ucRtc[1] % 10;
		Seg_Buf[5] = SEG_LINE;
		Seg_Buf[6] = ucRtc[2] / 10;
		Seg_Buf[7] = ucRtc[2] % 10;
		break;
	case 3:                                      /* 回显界面：HF 12000 / HA235959 */
		Seg_Buf[0] = SEG_H;
		if (Echo_Index == 0)
		{
			Seg_Buf[1] = SEG_F;
			Seg_Show_Num(Freq_Max, 2);
		}
		else
		{
			Seg_Buf[1] = SEG_A;
			for (i = 0; i < 3; i++)
			{
				Seg_Buf[2 + 2 * i] = ucRtc_Max[i] / 10;
				Seg_Buf[3 + 2 * i] = ucRtc_Max[i] % 10;
			}
		}
		break;
	}
}

void Led_Proc(void)
{
	ucLed[0] = (Seg_Disp_Mode == 0) ? Led_Blink : 0;      /* L1：频率界面 0.2s 闪烁 */

	if (Freq < 0)
		ucLed[1] = 1;                                      /* L2："LL" 时常亮 */
	else if (Freq > (long)Freq_Limit)
		ucLed[1] = Led_Blink;                              /* L2：超限 0.2s 闪烁 */
	else
		ucLed[1] = 0;
}

/* ============================================================ */
void Timer0_Init(void)          /* 计数器模式：对 P34（NE555）脉冲计数 */
{
	AUXR &= 0x7F;
	TMOD &= 0xF0;
	TMOD |= 0x05;
	TL0 = 0x00;
	TH0 = 0x00;
	TF0 = 0;
	TR0 = 1;
}

void Timer1_Init(void)          /* 1 毫秒@12.000MHz */
{
	AUXR &= 0xBF;
	TMOD &= 0x0F;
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
	Data_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	if (++Time_1s >= 1000)                      /* NE555 1s 闸门 */
	{
		Time_1s = 0;
		TR0 = 0;
		Freq_Gate = ((unsigned int)TH0 << 8) | TL0;
		TH0 = 0;
		TL0 = 0;
		TR0 = 1;
		Freq_Update = 1;
	}

	if (++Blink_Count >= 200)                   /* 0.2s 闪烁节拍 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}
}

void main(void)
{
	System_Init();

	Set_Rtc(ucRtc);

	Timer0_Init();
	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
