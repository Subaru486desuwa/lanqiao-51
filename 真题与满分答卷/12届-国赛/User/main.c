/*
 * ============================================================
 *  第十二届蓝桥杯单片机 国赛 —— 超声波测距（触发/定时采集 + 数据记录）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    DS1302 走时；超声波测距，采集方式两种：
 *      触发模式（C）：光敏电阻由“亮”变“暗”时测一次；
 *      定时模式（F）：DS1302 秒值是采集时间参数（2/3/5/7/9s）的整数倍时测一次。
 *    记录所有测量值的最大值（‾）、最小值（_）、平均值（-，1 位小数）。
 *    每次测距后 DAC 输出：≤10cm 1V，≥80cm 5V，中间线性。
 *    数据界面：时间 / 距离 / 数据记录；参数界面：P1 采集时间 / P2 距离参数（10~80cm）。
 *    S4 数据<->参数界面，S5 子界面切换，S8 距离界面切模式 / 记录界面切最大最小平均，
 *    S9 参数界面调整参数（循环）。
 *    L1~L3 指示时间/距离/记录子界面；L5 定时模式下连续 3 次距离在参数 ±5cm 内；
 *    L6 触发模式下光照为“亮”。
 *
 *  跳线：J5 = KBD（矩阵键盘，用到 S4 S5 S8 S9）
 *  资源分配：
 *    定时器1 : 1ms 节拍（数码管/LED 扫描、减速计数）
 *    PCA     : 超声波回波计时
 *    定时器0/2 : 本题未用
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "ds1302.h"
#include "iic.h"
#include "ultrasound.h"

/* 光敏亮/暗判断阈值（AD 值，带回差防抖；不同板子光敏差异大，上板后按实测调整） */
#define LIGHT_DARK_AD    60     /* 低于此值判为“暗”（约 1.2V） */
#define LIGHT_BRIGHT_AD  90     /* 高于此值判为“亮”（约 1.8V） */

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0;

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down  = 0;          /* 10ms  */
unsigned char Seg_Slow_Down  = 0;          /* 100ms */
unsigned char Data_Slow_Down = 0;          /* 100ms 读时间、读光敏、判断是否采集 */

/* ======================= 界面 ======================= */
bit Seg_Mode = 0;                          /* 0 数据界面 1 参数界面 */
unsigned char Data_Sub = 0;                /* 数据界面子界面：0 时间 1 距离 2 数据记录 */
bit Param_Sub = 0;                         /* 参数界面子界面：0 采集时间 P1 1 距离参数 P2 */
unsigned char Record_Type = 0;             /* 数据记录：0 最大值 1 最小值 2 平均值 */

/* ======================= 参数 ======================= */
code unsigned char Time_Param_Table[5] = {2, 3, 5, 7, 9};
unsigned char Time_Param_Index = 0;        /* 采集时间参数下标，默认 2s */
unsigned char Dist_Param = 20;             /* 距离参数 10~80cm，步进 10，默认 20cm */

/* ======================= 测量与记录 ======================= */
idata unsigned char ucRtc[3] = {20, 20, 1};    /* 上电初始时间 20-20-01 */
unsigned char Sec_Old = 0xff;              /* 上一次的秒值：秒变化时才判断定时采集 */
bit Measure_Mode = 0;                      /* 0 触发模式（C） 1 定时模式（F） */
bit Light_Bright = 1;                      /* 当前光照状态：1 亮 0 暗 */
unsigned char Light_Ad = 0;

unsigned int  Distance = 0;                /* 最近一次距离（cm） */
unsigned int  Dist_Max = 0;
unsigned int  Dist_Min = 0;
unsigned long Dist_Sum = 0;
unsigned int  Dist_Count = 0;
unsigned int  Dist_Avg_10x = 0;            /* 平均值 ×10 */
unsigned char In_Range_Count = 0;          /* 定时模式下连续落在 参数±5cm 内的次数 */

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	switch (Key_Down)
	{
	case 4:                                         /* S4：数据界面 <-> 参数界面 */
		Seg_Mode = !Seg_Mode;
		Data_Sub = 0;                               /* 回到数据界面默认显示时间 */
		Param_Sub = 0;                              /* 进入参数界面默认显示采集时间 */
		break;
	case 5:                                         /* S5：子界面切换 */
		if (Seg_Mode == 0)
		{
			Data_Sub = (Data_Sub + 1) % 3;          /* 时间 -> 距离 -> 记录 -> 时间 */
			if (Data_Sub == 2)
				Record_Type = 0;                    /* 进入记录界面先显示最大值 */
		}
		else
			Param_Sub = !Param_Sub;                 /* P1 <-> P2 */
		break;
	case 8:                                         /* S8：仅数据界面的距离/记录子界面有效 */
		if (Seg_Mode == 0 && Data_Sub == 1)
		{
			Measure_Mode = !Measure_Mode;           /* 触发 <-> 定时 */
			In_Range_Count = 0;
		}
		else if (Seg_Mode == 0 && Data_Sub == 2)
			Record_Type = (Record_Type + 1) % 3;    /* 最大 -> 最小 -> 平均 */
		break;
	case 9:                                         /* S9：仅参数界面有效，循环调整 */
		if (Seg_Mode == 1)
		{
			if (Param_Sub == 0)
				Time_Param_Index = (Time_Param_Index + 1) % 5;   /* 2->3->5->7->9->2 */
			else
			{
				Dist_Param = (Dist_Param >= 80) ? 10 : Dist_Param + 10;   /* 10->...->80->10 */
				In_Range_Count = 0;                 /* 参数变了，重新统计连续次数 */
			}
		}
		break;
	}
}

/* DAC：≤10cm 1V（51），≥80cm 5V（255），中间线性：51 + (d-10)*204/70 */
void Dac_Update(void)
{
	unsigned char dac;

	if (Distance <= 10)
		dac = 51;
	else if (Distance >= 80)
		dac = 255;
	else
		dac = 51 + (Distance - 10) * 204 / 70;     /* 69 * 204 = 14076，不溢出 */
	Da_Write(dac);
}

/* 测一次距离，并更新记录、L5 统计、DAC 输出 */
void Measure(void)
{
	Distance = Ut_Wave_Data();

	if (Dist_Count == 0)
	{
		Dist_Max = Distance;
		Dist_Min = Distance;
	}
	else
	{
		if (Distance > Dist_Max) Dist_Max = Distance;
		if (Distance < Dist_Min) Dist_Min = Distance;
	}
	if (Dist_Count < 60000)
	{
		Dist_Count++;
		Dist_Sum += Distance;
	}
	Dist_Avg_10x = (unsigned int)((Dist_Sum * 10 + Dist_Count / 2) / Dist_Count);   /* 四舍五入到 0.1 */

	if (Measure_Mode == 1)                          /* L5 只在定时模式下统计 */
	{
		if (Distance + 5 >= Dist_Param && Distance <= Dist_Param + 5)
		{
			if (In_Range_Count < 3) In_Range_Count++;
		}
		else
			In_Range_Count = 0;
	}

	Dac_Update();
}

/* 100ms：读时间、读光敏，判断两种采集条件 */
void Data_Proc(void)
{
	unsigned char trig = 0;

	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	Read_Rtc(ucRtc);
	Light_Ad = Ad_Read(AD_LIGHT);

	/* 亮/暗判断（回差），由亮变暗的那一刻在触发模式下测一次 */
	if (Light_Bright && Light_Ad < LIGHT_DARK_AD)
	{
		Light_Bright = 0;
		if (Measure_Mode == 0)
			trig = 1;
	}
	else if (!Light_Bright && Light_Ad > LIGHT_BRIGHT_AD)
		Light_Bright = 1;

	/* 定时模式：秒值刚变化且是采集时间的整数倍时测一次（同一秒只测一次） */
	if (ucRtc[2] != Sec_Old)
	{
		Sec_Old = ucRtc[2];
		if (Measure_Mode == 1 && ucRtc[2] % Time_Param_Table[Time_Param_Index] == 0)
			trig = 1;
	}

	if (trig)
		Measure();
}

/* 从第 8 位（下标 7）往左写数字，高位 0 熄灭，最多写到下标 first */
void Seg_Fill_Num(unsigned int num, unsigned char first)
{
	unsigned char i;

	for (i = 7; ; i--)
	{
		Seg_Buf[i] = num % 10;
		num /= 10;
		if (num == 0 || i == first)
			break;
	}
}

void Seg_Proc(void)
{
	unsigned char i;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	if (Seg_Mode == 0)
	{
		switch (Data_Sub)
		{
		case 0:                                     /* 20-20-01 */
			Seg_Buf[0] = ucRtc[0] / 10;
			Seg_Buf[1] = ucRtc[0] % 10;
			Seg_Buf[2] = SEG_LINE;
			Seg_Buf[3] = ucRtc[1] / 10;
			Seg_Buf[4] = ucRtc[1] % 10;
			Seg_Buf[5] = SEG_LINE;
			Seg_Buf[6] = ucRtc[2] / 10;
			Seg_Buf[7] = ucRtc[2] % 10;
			break;
		case 1:                                     /* LC    35 / LF    35 */
			Seg_Buf[0] = SEG_L;
			Seg_Buf[1] = Measure_Mode ? SEG_F : SEG_C;
			Seg_Fill_Num(Distance, 5);
			break;
		case 2:                                     /* H‾    90 / H_    10 / H-  45.5 */
			Seg_Buf[0] = SEG_H;
			if (Record_Type == 0)
			{
				Seg_Buf[1] = SEG_TOP;
				Seg_Fill_Num(Dist_Max, 5);
			}
			else if (Record_Type == 1)
			{
				Seg_Buf[1] = SEG_BOT;
				Seg_Fill_Num(Dist_Min, 5);
			}
			else
			{
				Seg_Buf[1] = SEG_LINE;
				Seg_Fill_Num(Dist_Avg_10x, 4);
				if (Dist_Avg_10x < 10)
					Seg_Buf[6] = 0;                 /* 不足 1.0 时补出个位 0：0.5 */
				Seg_Point[6] = 1;
			}
			break;
		}
	}
	else
	{
		Seg_Buf[0] = SEG_P;
		if (Param_Sub == 0)                         /* P1     2 */
		{
			Seg_Buf[1] = 1;
			Seg_Fill_Num(Time_Param_Table[Time_Param_Index], 6);
		}
		else                                        /* P2    20 */
		{
			Seg_Buf[1] = 2;
			Seg_Fill_Num(Dist_Param, 6);
		}
	}
}

void Led_Proc(void)
{
	ucLed[0] = (Seg_Mode == 0 && Data_Sub == 0);           /* L1：时间子界面 */
	ucLed[1] = (Seg_Mode == 0 && Data_Sub == 1);           /* L2：距离子界面 */
	ucLed[2] = (Seg_Mode == 0 && Data_Sub == 2);           /* L3：数据记录子界面 */
	ucLed[4] = (Measure_Mode == 1 && In_Range_Count >= 3); /* L5：定时模式连续 3 次在参数±5cm 内 */
	ucLed[5] = (Measure_Mode == 0 && Light_Bright);        /* L6：触发模式下光照“亮” */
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
	Data_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);
}

void main(void)
{
	System_Init();                  /* 第一句：关 LED/蜂鸣器/继电器 */

	Set_Rtc(ucRtc);                 /* 初始时间 20-20-01 */
	Light_Bright = (Ad_Read(AD_LIGHT) >= LIGHT_DARK_AD);   /* 先确定当前亮暗，上电不误触发 */
	Dac_Update();                   /* 还没测距：按 0cm 输出 1V */

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
