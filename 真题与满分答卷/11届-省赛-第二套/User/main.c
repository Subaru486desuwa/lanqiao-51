/*
 * ============================================================
 *  第十一届蓝桥杯单片机 省赛（第二场）—— 温度监测与 DAC 输出
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51
 *
 *  功能概述：
 *    - DS18B20 测温（整数显示），界面 "C      26"
 *    - 参数：温度上限 TMAX（默认 30）、温度下限 TMIN（默认 20），界面 "P  30 20"
 *    - S4 界面切换（数据 <-> 参数）；退出参数界面时做合理性检查：
 *         TMAX >= TMIN -> 参数生效，L4 熄灭；否则放弃本次修改（恢复原有效值），L4 点亮
 *    - S5 切换选择 TMAX / TMIN   S6 加 1   S7 减 1（S5~S7 仅参数界面有效）
 *    - DAC：T>TMAX 输出 4V；TMIN<=T<=TMAX 输出 3V；T<TMIN 输出 2V
 *    - L1 T>TMAX  L2 TMIN<=T<=TMAX  L3 T<TMIN  L4 参数设置错误
 *
 *  跳线：J5 = BTN（独立按键 S4~S7）；J13 = IO 模式
 *
 *  资源分配：
 *    定时器1 : 1ms 节拍（数码管/LED 扫描、减速）
 *    单总线  : DS18B20      I2C : PCF8591（DAC）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "onewire.h"
#include "iic.h"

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
unsigned int  Data_Slow_Down = 500;        /* 500ms 测温 + 刷新 DAC；初值=周期 -> 上电立即读一次 */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 数据界面（上电默认） 1 参数界面 */
unsigned char Temperature = 0;             /* 当前温度（整数 ℃，显示与比较都用它） */

unsigned char T_Max = 30;                  /* 生效的 TMAX */
unsigned char T_Min = 20;                  /* 生效的 TMIN */
unsigned char T_Max_Set = 30;              /* 参数界面里正在修改的临时值 */
unsigned char T_Min_Set = 20;
unsigned char Param_Index = 1;             /* 0 选中 TMAX  1 选中 TMIN */
bit Param_Err = 0;                         /* 1：上一次参数设置不合理（L4 点亮） */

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
	case 4:                                  /* S4：数据界面 <-> 参数界面 */
		if (Seg_Disp_Mode == 0)              /* 进入：从生效值复制一份来改 */
		{
			T_Max_Set = T_Max;
			T_Min_Set = T_Min;
			Param_Index = 1;
			Seg_Disp_Mode = 1;
		}
		else                                 /* 退出：合理性检查 */
		{
			if (T_Max_Set >= T_Min_Set)
			{
				T_Max = T_Max_Set;
				T_Min = T_Min_Set;
				Param_Err = 0;
			}
			else                             /* 不合理：放弃修改，保持原有效参数 */
				Param_Err = 1;
			Seg_Disp_Mode = 0;
		}
		break;

	case 5:                                  /* S5：切换 TMAX / TMIN（仅参数界面） */
		if (Seg_Disp_Mode == 1)
			Param_Index ^= 1;
		break;

	case 6:                                  /* S6：加 1（仅参数界面，上限 99） */
		if (Seg_Disp_Mode == 1)
		{
			if (Param_Index == 0)
			{
				if (T_Max_Set < 99) T_Max_Set++;
			}
			else
			{
				if (T_Min_Set < 99) T_Min_Set++;
			}
		}
		break;

	case 7:                                  /* S7：减 1（仅参数界面，下限 0） */
		if (Seg_Disp_Mode == 1)
		{
			if (Param_Index == 0)
			{
				if (T_Max_Set > 0) T_Max_Set--;
			}
			else
			{
				if (T_Min_Set > 0) T_Min_Set--;
			}
		}
		break;
	}
}

/* 500ms 读一次温度，并按“生效参数”刷新 DAC */
void Data_Proc(void)
{
	float t;

	if (Data_Slow_Down < 500) return;
	Data_Slow_Down = 0;

	t = rd_temperature();
	if (t < 0) t = 0;
	if (t > 99) t = 99;
	Temperature = (unsigned char)t;          /* 取整数部分 */

	if (Temperature > T_Max)
		Da_Write(204);                       /* 4.0V */
	else if (Temperature >= T_Min)
		Da_Write(153);                       /* 3.0V */
	else
		Da_Write(102);                       /* 2.0V */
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

	if (Seg_Disp_Mode == 0)                  /* 数据：C      26 */
	{
		Seg_Buf[0] = SEG_C;
		Seg_Buf[6] = Temperature / 10 % 10;
		Seg_Buf[7] = Temperature % 10;
	}
	else                                     /* 参数：P  30 20（显示正在修改的值） */
	{
		Seg_Buf[0] = SEG_P;
		Seg_Buf[3] = T_Max_Set / 10 % 10;
		Seg_Buf[4] = T_Max_Set % 10;
		Seg_Buf[6] = T_Min_Set / 10 % 10;
		Seg_Buf[7] = T_Min_Set % 10;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	/* L1~L3 用“生效参数”判断，参数界面里改临时值不影响 */
	ucLed[0] = (Temperature > T_Max);                            /* L1 */
	ucLed[1] = (Temperature >= T_Min && Temperature <= T_Max);   /* L2 */
	ucLed[2] = (Temperature < T_Min);                            /* L3 */
	ucLed[3] = Param_Err;                                        /* L4 */
	for (i = 4; i < 8; i++)
		ucLed[i] = 0;
}

/* ============================================================ */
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
	if (Data_Slow_Down < 60000) Data_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);
}

void Delay750ms(void)           /* @12.000MHz，STC-ISP 生成 */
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
	System_Init();                          /* 1. 第一句：关 LED/蜂鸣器/继电器 */

	rd_temperature();                       /* 2. 先启动一次转换，避开上电 85℃ */
	Delay750ms();

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
