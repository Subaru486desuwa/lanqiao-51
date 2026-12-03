/*
 * ============================================================
 *  第十四届蓝桥杯单片机 省赛 —— 温湿度监测设备（参考满分答卷）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    - 时间界面：HH-MM-SS（DS1302）
 *    - 光敏电阻（PCF8591 AIN1）由“亮”变“暗”触发一次采集：
 *        DS18B20 温度 + NE555 频率换算湿度（200~2000Hz -> 10~90%，范围外为无效数据）；
 *        采集后显示 3s 温湿度界面再返回原界面，这 3s 内不再触发、按键无效
 *    - 回显界面：温度回显（最大/平均）、湿度回显（最大/平均）、时间回显（触发次数/最近触发时间）
 *        湿度无效的那次采集：湿度显示 AA，温度/湿度/次数/时间都不计入回显统计
 *    - 参数界面：温度参数 0~99，默认 30
 *    - L1 时间界面 / L2 回显界面 / L3 温湿度界面；L4 采集温度 > 参数时 0.1s 闪烁；
 *      L5 湿度无效时点亮；L6 本次温度、湿度都比上次大时点亮
 *
 *  按键（矩阵 J5=KBD）：S4 切换界面  S5 回显子界面  S8/S9 参数加/减
 *                      S9 在时间回显下长按 ≥2s 松开 = 清除全部记录
 *  跳线：J5 = KBD，J13 = P34-SIGNAL（NE555 输出接 P34）
 *
 *  资源分配：
 *    定时器0 : 计数器模式，P34 对 NE555 脉冲计数
 *    定时器1 : 1ms 节拍（数码管/LED 扫描、减速、1s 测频闸门、3s 计时、闪烁、长按计时）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "ds1302.h"
#include "onewire.h"
#include "iic.h"

/* 光敏阈值（AD 值，0~255）：遮住 RD1 时变小。中间留回差，避免在阈值附近来回触发。
 * 不同板子差别较大，上板时先看一下实际 AD 值再调。 */
#define LIGHT_DARK    50
#define LIGHT_BRIGHT  70

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;
unsigned int  Key_Press_Time = 0;          /* 当前按键已按住的时间（ms） */

/* ======================= 减速计数 ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned char Data_Slow_Down = 0;          /* 100ms */
unsigned char Data_Tick = 0;               /* 100ms 计数，5 次读一次温度 */

/* ======================= 界面 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 时间  1 回显  2 参数 */
unsigned char Echo_Mode = 0;               /* 回显子界面：0 温度  1 湿度  2 时间 */
bit Collect_Show = 0;                      /* 1 = 正在显示温湿度界面（采集后 3s） */
unsigned int  Collect_Ms = 0;              /* 温湿度界面已显示的时间（中断里累加） */

/* ======================= 实时数据 ======================= */
idata unsigned char ucRtc[3] = {13, 3, 5}; /* 上电时间 13:03:05 */
unsigned int  Temperature_10x = 0;         /* 实时温度 ×10，每 500ms 更新 */
unsigned int  Freq = 0;                    /* NE555 频率（Hz），中断里每 1s 更新 */
unsigned int  Time_1s = 0;                 /* 1s 测频闸门 */
unsigned char Light_Ad = 0;                /* 光敏 AD 值 */
bit Light_Dark = 0;                        /* 当前是否“暗” */
unsigned char Para_Temp = 30;              /* 温度参数 0~99 */

/* ======================= 最近一次采集 ======================= */
bit Sample_Exist = 0;                      /* 上电后是否采集过 */
bit Sample_Valid = 0;                      /* 最近一次湿度是否有效 */
unsigned int  Sample_Temp_10x = 0;         /* 最近一次采集的温度 ×10 */
unsigned char Sample_Humi = 0;             /* 最近一次采集的湿度 %（有效时才有意义） */

/* ======================= 回显记录（只统计有效数据） ======================= */
unsigned int  Rec_Num = 0;                 /* 有效触发次数（显示时封顶 99） */
unsigned int  Temp_Max_10x = 0;
unsigned long Temp_Sum_10x = 0;            /* 99 次 × 999 会超过 65535，用 long */
unsigned char Humi_Max = 0;
unsigned long Humi_Sum = 0;
idata unsigned char Rec_Time[2] = {0, 0};  /* 最近一次有效触发的 时、分 */
unsigned int  Last_Temp_10x = 0;           /* 上一次有效采集，用于 L6 */
unsigned char Last_Humi = 0;
bit Rise_Flag = 0;                         /* L6：本次温湿度都比上次大 */

bit Led_Blink = 0;                         /* 0.1s 翻转一次 */
unsigned char Blink_Count = 0;

/* ============================================================ */
/* 清除全部回显记录（时间回显下长按 S9） */
void Rec_Clear(void)
{
	Rec_Num = 0;
	Temp_Max_10x = 0;
	Temp_Sum_10x = 0;
	Humi_Max = 0;
	Humi_Sum = 0;
	Rec_Time[0] = 0;
	Rec_Time[1] = 0;
	Last_Temp_10x = 0;
	Last_Humi = 0;
	Rise_Flag = 0;
}

/* 触发一次采集：快照温度、频率 -> 湿度，有效则计入回显统计，然后进入 3s 温湿度界面 */
void Collect_Start(void)
{
	unsigned int f;

	EA = 0;                                  /* Freq 在中断里更新且是 16 位，读的时候关中断防止读到一半 */
	f = Freq;
	EA = 1;

	Sample_Exist = 1;
	Sample_Temp_10x = Temperature_10x;

	if (f >= 200 && f <= 2000)
	{
		Sample_Valid = 1;
		Sample_Humi = (f - 200) * 2 / 45 + 10;   /* 线性：(f-200)/1800*80+10，整数截断 */

		/* L6：至少已有 1 次有效记录（本次是第 2 次及以后），且温度、湿度都比上次大 */
		Rise_Flag = (Rec_Num >= 1) && (Sample_Temp_10x > Last_Temp_10x) && (Sample_Humi > Last_Humi);

		Rec_Num++;
		Temp_Sum_10x += Sample_Temp_10x;
		Humi_Sum += Sample_Humi;
		if (Sample_Temp_10x > Temp_Max_10x) Temp_Max_10x = Sample_Temp_10x;
		if (Sample_Humi > Humi_Max) Humi_Max = Sample_Humi;
		Rec_Time[0] = ucRtc[0];
		Rec_Time[1] = ucRtc[1];
		Last_Temp_10x = Sample_Temp_10x;
		Last_Humi = Sample_Humi;
	}
	else
		Sample_Valid = 0;                    /* 无效：显示 AA、L5 亮，不计入任何统计 */

	Collect_Ms = 0;                          /* 先清计时再置标志，中断只在标志为 1 时累加 */
	Collect_Show = 1;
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

	if (Key_Down)
		Key_Press_Time = 0;

	if (Collect_Show) return;                /* 温湿度界面下所有按键无效 */

	switch (Key_Down)
	{
	case 4:                                  /* 时间 -> 回显 -> 参数 -> 时间 */
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
		Echo_Mode = 0;                       /* 每次进入回显都从温度回显开始 */
		break;
	case 5:                                  /* 回显界面下切换子界面 */
		if (Seg_Disp_Mode == 1)
			Echo_Mode = (Echo_Mode + 1) % 3;
		break;
	case 8:                                  /* 参数界面：加 1 */
		if (Seg_Disp_Mode == 2 && Para_Temp < 99)
			Para_Temp++;
		break;
	case 9:                                  /* 参数界面：减 1 */
		if (Seg_Disp_Mode == 2 && Para_Temp > 0)
			Para_Temp--;
		break;
	}

	/* 时间回显子界面下：S9 长按超过 2s 后松开 -> 清除全部记录（其他界面长按无效） */
	if (Key_Up == 9 && Seg_Disp_Mode == 1 && Echo_Mode == 2 && Key_Press_Time >= 2000)
		Rec_Clear();
}

void Data_Proc(void)
{
	float t;
	unsigned char dark_old;

	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	Read_Rtc(ucRtc);                         /* 100ms 读一次时间 */

	if (++Data_Tick >= 5)                    /* 500ms 读一次温度 */
	{
		Data_Tick = 0;
		t = rd_temperature();
		Temperature_10x = (t > 0) ? (unsigned int)(t * 10) : 0;
	}

	/* 光敏：带回差的亮/暗判断 + 边沿检测，只有“亮 -> 暗”触发一次 */
	Light_Ad = Ad_Read(AD_LIGHT);
	dark_old = Light_Dark;
	if (Light_Ad < LIGHT_DARK)
		Light_Dark = 1;
	else if (Light_Ad > LIGHT_BRIGHT)
		Light_Dark = 0;
	if (Light_Dark && !dark_old && !Collect_Show)   /* 3s 温湿度界面内不再触发 */
		Collect_Start();
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int avg_10x;
	unsigned char cnt;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	if (Collect_Show)                        /* 温湿度界面：E  25-50（湿度无效显示 AA） */
	{
		Seg_Buf[0] = SEG_E;
		Seg_Buf[3] = Sample_Temp_10x / 100 % 10;
		Seg_Buf[4] = Sample_Temp_10x / 10 % 10;
		Seg_Buf[5] = SEG_LINE;
		if (Sample_Valid)
		{
			Seg_Buf[6] = Sample_Humi / 10 % 10;
			Seg_Buf[7] = Sample_Humi % 10;
		}
		else
		{
			Seg_Buf[6] = SEG_A;
			Seg_Buf[7] = SEG_A;
		}
		return;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                  /* 时间界面 13-03-05 */
		Seg_Buf[0] = ucRtc[0] / 10;
		Seg_Buf[1] = ucRtc[0] % 10;
		Seg_Buf[2] = SEG_LINE;
		Seg_Buf[3] = ucRtc[1] / 10;
		Seg_Buf[4] = ucRtc[1] % 10;
		Seg_Buf[5] = SEG_LINE;
		Seg_Buf[6] = ucRtc[2] / 10;
		Seg_Buf[7] = ucRtc[2] % 10;
		break;

	case 1:                                  /* 回显界面 */
		if (Echo_Mode == 0)                  /* 温度回显：C 28-25.6（最大值取整，平均值 1 位小数） */
		{
			Seg_Buf[0] = SEG_C;
			if (Rec_Num == 0) break;         /* 无记录：只显示提示符 */
			Seg_Buf[2] = Temp_Max_10x / 100 % 10;
			Seg_Buf[3] = Temp_Max_10x / 10 % 10;
			Seg_Buf[4] = SEG_LINE;
			avg_10x = (Temp_Sum_10x + Rec_Num / 2) / Rec_Num;              /* 四舍五入到 0.1 */
			Seg_Buf[5] = avg_10x / 100 % 10;
			Seg_Buf[6] = avg_10x / 10 % 10;
			Seg_Point[6] = 1;
			Seg_Buf[7] = avg_10x % 10;
		}
		else if (Echo_Mode == 1)             /* 湿度回显：H 60-52.5 */
		{
			Seg_Buf[0] = SEG_H;
			if (Rec_Num == 0) break;
			Seg_Buf[2] = Humi_Max / 10 % 10;
			Seg_Buf[3] = Humi_Max % 10;
			Seg_Buf[4] = SEG_LINE;
			avg_10x = (Humi_Sum * 10 + Rec_Num / 2) / Rec_Num;
			Seg_Buf[5] = avg_10x / 100 % 10;
			Seg_Buf[6] = avg_10x / 10 % 10;
			Seg_Point[6] = 1;
			Seg_Buf[7] = avg_10x % 10;
		}
		else                                 /* 时间回显：F 次数(2 位) 时-分 */
		{
			cnt = (Rec_Num > 99) ? 99 : Rec_Num;
			Seg_Buf[0] = SEG_F;
			Seg_Buf[1] = cnt / 10;
			Seg_Buf[2] = cnt % 10;
			if (Rec_Num == 0) break;         /* 无记录：触发时间熄灭 */
			Seg_Buf[3] = Rec_Time[0] / 10;
			Seg_Buf[4] = Rec_Time[0] % 10;
			Seg_Buf[5] = SEG_LINE;
			Seg_Buf[6] = Rec_Time[1] / 10;
			Seg_Buf[7] = Rec_Time[1] % 10;
		}
		break;

	case 2:                                  /* 参数界面：P     30 */
		Seg_Buf[0] = SEG_P;
		Seg_Buf[6] = Para_Temp / 10;
		Seg_Buf[7] = Para_Temp % 10;
		break;
	}
}

void Led_Proc(void)
{
	ucLed[0] = (!Collect_Show && Seg_Disp_Mode == 0);       /* L1 时间界面 */
	ucLed[1] = (!Collect_Show && Seg_Disp_Mode == 1);       /* L2 回显界面 */
	ucLed[2] = Collect_Show;                                /* L3 温湿度界面 */
	ucLed[3] = (Sample_Exist && Sample_Temp_10x > Para_Temp * 10) ? Led_Blink : 0;  /* L4 */
	ucLed[4] = (Sample_Exist && !Sample_Valid);             /* L5 湿度无效，直到下次有效 */
	ucLed[5] = Rise_Flag;                                   /* L6 */
	ucLed[6] = 0;
	ucLed[7] = 0;
}

/* ============================================================ */
void Timer0_Init(void)          /* 计数器模式：对 P34 脉冲计数 */
{
	AUXR &= 0x7F;
	TMOD &= 0xF0;
	TMOD |= 0x05;               /* T0：16 位不自动重装，C/T=1 计数 */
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
	if (Key_Old && Key_Press_Time < 60000) Key_Press_Time++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	/* NE555 1s 闸门 */
	if (++Time_1s >= 1000)
	{
		Time_1s = 0;
		TR0 = 0;
		Freq = ((unsigned int)TH0 << 8) | TL0;
		TH0 = 0;
		TL0 = 0;
		TR0 = 1;
	}

	/* 温湿度界面停留 3s 后自动返回原界面 */
	if (Collect_Show)
	{
		if (++Collect_Ms >= 3000)
			Collect_Show = 0;
	}

	/* 0.1s 闪烁节拍 */
	if (++Blink_Count >= 100)
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}
}

void Delay750ms(void)           /* @12.000MHz */
{
	unsigned char i, j, k;

	i = 35;
	j = 51;
	k = 182;
	do
	{
		do
		{
			while (--k);
		} while (--j);
	} while (--i);
}

void main(void)
{
	float t;

	System_Init();                           /* 第一句：关 LED/蜂鸣器/继电器 */
	Set_Rtc(ucRtc);                          /* 初始时间 13:03:05 */

	rd_temperature();                        /* 先启动一次转换，避开上电 85℃ */
	Delay750ms();
	t = rd_temperature();
	Temperature_10x = (t > 0) ? (unsigned int)(t * 10) : 0;

	/* 上电时如果本来就是暗的，不能算一次“亮 -> 暗” */
	Light_Dark = (Ad_Read(AD_LIGHT) < LIGHT_DARK);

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
