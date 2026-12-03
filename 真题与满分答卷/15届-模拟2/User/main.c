/*
 * ============================================================
 *  第十五届蓝桥杯单片机 模拟赛 —— 温度/光照度控制 DAC 输出（满分答卷）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述（题面为还原版，不确定之处见 题目.md）：
 *    1. 两种控制模式：模式 1 温度控制（DS18B20），模式 2 光照度控制（光敏电阻 AIN1）。
 *    2. 两个界面：模式界面（"1"+温度 / "2"+光照度）、输出界面（"U"+DAC 输出电压）。
 *    3. DAC：模式 1  温度 ≤10℃ 1V，≥40℃ 5V，之间线性；
 *            模式 2  光照度 ≤10 1V，≥240 5V，之间线性。
 *    4. L1：温度控制模式点亮；L2：光照度控制模式点亮。
 *
 *  跳线：J5 = KBD（只用 S4、S5；若题目要求 BTN，把 key.h 的 KEY_MODE_BTN 改为 1，键号不变）
 *  资源：定时器1 1ms 节拍；DS18B20；PCF8591 AIN1 + DAC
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
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned char Data_Slow_Down = 0;          /* 100ms：光照度 + DAC */
unsigned char Temp_Count = 0;              /* 每 5 个 100ms 读一次温度 */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 模式界面 1 输出界面 */
unsigned char Ctrl_Mode = 0;               /* 0 温度控制（模式 1） 1 光照度控制（模式 2） */
int  Temperature_10x = 0;                  /* 温度 ×10（可能为负） */
unsigned char Light = 0;                   /* 光照度：直接用光敏 AD 值 0~255 */
unsigned int  Voltage_100x = 100;          /* DAC 输出电压 ×100 */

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
	case 4:                                      /* S4 模式切换：只在模式界面有效 */
		if (Seg_Disp_Mode == 0)
			Ctrl_Mode ^= 1;
		break;
	case 5:                                      /* S5 界面切换：模式界面 ↔ 输出界面 */
		Seg_Disp_Mode ^= 1;
		break;
	}
}

/* 计算 DAC 输出电压（×100）：两点式线性 + 两端限幅 */
unsigned int Calc_Voltage_100x(void)
{
	if (Ctrl_Mode == 0)                          /* 温度：10℃→1V，40℃→5V */
	{
		if (Temperature_10x <= 100) return 100;
		if (Temperature_10x >= 400) return 500;
		return (unsigned int)(100 + (Temperature_10x - 100) * 4L / 3);     /* 400/300 */
	}
	else                                         /* 光照度：10→1V，240→5V */
	{
		if (Light <= 10) return 100;
		if (Light >= 240) return 500;
		return (unsigned int)(100 + (Light - 10) * 400L / 230);
	}
}

void Data_Proc(void)
{
	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	if (++Temp_Count >= 5)                       /* 温度 500ms 读一次（读到的是上一次启动的转换结果） */
	{
		Temp_Count = 0;
		Temperature_10x = (int)(rd_temperature() * 10);
	}

	Light = Ad_Read(AD_LIGHT);
	Voltage_100x = Calc_Voltage_100x();
	Da_Write((unsigned char)(Voltage_100x * 51UL / 100));               /* 5.00V -> 255 */
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int  t;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	if (Seg_Disp_Mode == 0)
	{
		if (Ctrl_Mode == 0)                      /* 模式 1：1    25.6（固定 3 位，1 位小数） */
		{
			t = (Temperature_10x > 0) ? (unsigned int)Temperature_10x : 0;
			Seg_Buf[0] = 1;
			Seg_Buf[5] = t / 100 % 10;
			Seg_Buf[6] = t / 10 % 10;
			Seg_Point[6] = 1;
			Seg_Buf[7] = t % 10;
		}
		else                                     /* 模式 2：2    123（3 位，高位熄灭） */
		{
			Seg_Buf[0] = 2;
			Seg_Buf[5] = (Light >= 100) ? Light / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = (Light >= 10) ? Light / 10 % 10 : SEG_OFF;
			Seg_Buf[7] = Light % 10;
		}
	}
	else                                         /* 输出界面：U     3.4 */
	{
		Seg_Buf[0] = SEG_U;
		Seg_Buf[6] = Voltage_100x / 100 % 10;
		Seg_Point[6] = 1;
		Seg_Buf[7] = Voltage_100x / 10 % 10;
	}
}

void Led_Proc(void)
{
	ucLed[0] = (Ctrl_Mode == 0);                 /* L1：温度控制模式 */
	ucLed[1] = (Ctrl_Mode == 1);                 /* L2：光照度控制模式 */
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
	Data_Slow_Down++;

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
	System_Init();

	rd_temperature();                       /* 先启动一次转换，避开上电 85℃ */
	Delay750ms();
	Temperature_10x = (int)(rd_temperature() * 10);

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
