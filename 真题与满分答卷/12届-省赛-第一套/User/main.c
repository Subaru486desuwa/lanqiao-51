/*
 * ============================================================
 *  第十二届蓝桥杯单片机 省赛（第一场）—— 温度测量与 DAC 输出
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    DS18B20 测温，按“模式 1 / 模式 2”由 PCF8591 DAC 输出对应电压；
 *    三个界面：温度 C（XX.XX）、参数 P（XX）、DAC 输出 A（X.XX）。
 *    模式 1：温度 < 温度参数 输出 0V，否则 5V；
 *    模式 2：≤20℃ 输出 1V，≥40℃ 输出 4V，中间线性（V = 0.15T - 2）。
 *    S4 界面切换，S5 模式切换，S8 参数减，S9 参数加（仅参数界面有效，退出参数界面才生效）。
 *    L1 模式 1 指示，L2/L3/L4 分别指示温度/参数/DAC 界面。
 *
 *  跳线：J5 = KBD（矩阵键盘，用到 S4 S5 S8 S9）
 *  资源分配：
 *    定时器1 : 1ms 节拍（数码管/LED 扫描、减速计数）
 *    定时器0/2、PCA : 本题未用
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
unsigned int  Temp_Slow_Down = 800;        /* 800ms 读一次温度（初值 800：上电第一圈就读） */
unsigned char Dac_Slow_Down  = 100;        /* 100ms 刷新一次 DAC */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 温度界面 1 参数界面 2 DAC 输出界面 */
bit Dac_Mode = 0;                          /* 0 = 模式 1，1 = 模式 2 */
unsigned int  Temperature_100x = 0;        /* 温度 ×100（24.25℃ -> 2425） */
unsigned char Temp_Param = 25;             /* 生效的温度参数（默认 25℃） */
unsigned char Temp_Param_Set = 25;         /* 参数界面里修改的临时值 */
unsigned int  Dac_Voltage_100x = 0;        /* DAC 输出电压 ×100（3.25V -> 325） */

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
	case 4:                                         /* S4：温度 -> 参数 -> DAC -> 温度 */
		if (Seg_Disp_Mode == 1)
			Temp_Param = Temp_Param_Set;            /* 退出参数界面时参数才生效 */
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
		if (Seg_Disp_Mode == 1)
			Temp_Param_Set = Temp_Param;            /* 进入参数界面：从当前生效值开始改 */
		break;
	case 5:                                         /* S5：模式 1 / 模式 2 切换（任意界面） */
		Dac_Mode = !Dac_Mode;
		break;
	case 8:                                         /* S8：减（仅参数界面有效） */
		if (Seg_Disp_Mode == 1 && Temp_Param_Set > 0)
			Temp_Param_Set--;
		break;
	case 9:                                         /* S9：加（仅参数界面有效） */
		if (Seg_Disp_Mode == 1 && Temp_Param_Set < 99)
			Temp_Param_Set++;
		break;
	}
}

/* 读温度：800ms 一次（DS18B20 12 位转换最长 750ms） */
void Temp_Proc(void)
{
	float t;

	if (Temp_Slow_Down < 800) return;
	Temp_Slow_Down = 0;

	t = rd_temperature();
	if (t < 0)                                      /* 本题不考虑零下温度，按 0 处理 */
		t = 0;
	Temperature_100x = (unsigned int)(t * 100);
}

/* 计算并输出 DAC：100ms 一次，模式/参数一变马上跟上 */
void Dac_Proc(void)
{
	if (Dac_Slow_Down < 100) return;
	Dac_Slow_Down = 0;

	if (Dac_Mode == 0)                              /* 模式 1：用“生效”的参数比较 */
	{
		if (Temperature_100x < (unsigned int)Temp_Param * 100)
			Dac_Voltage_100x = 0;
		else
			Dac_Voltage_100x = 500;
	}
	else                                            /* 模式 2：分段线性，两端限幅 */
	{
		if (Temperature_100x <= 2000)
			Dac_Voltage_100x = 100;
		else if (Temperature_100x >= 4000)
			Dac_Voltage_100x = 400;
		else                                        /* V = 0.15T - 2  ->  V100 = T100 * 3 / 20 - 200 */
			Dac_Voltage_100x = Temperature_100x * 3 / 20 - 200;
	}

	/* 电压 -> 数字量：255 对应 5.00V，四舍五入（500 * 51 = 25500 不溢出） */
	Da_Write((unsigned char)((Dac_Voltage_100x * 51 + 50) / 100));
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

	switch (Seg_Disp_Mode)
	{
	case 0:                                         /* C   24.25 */
		Seg_Buf[0] = SEG_C;
		Seg_Buf[4] = (Temperature_100x >= 1000) ? Temperature_100x / 1000 % 10 : SEG_OFF;
		Seg_Buf[5] = Temperature_100x / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6] = Temperature_100x / 10 % 10;
		Seg_Buf[7] = Temperature_100x % 10;
		break;
	case 1:                                         /* P      25（显示正在修改的临时值） */
		Seg_Buf[0] = SEG_P;
		Seg_Buf[6] = (Temp_Param_Set >= 10) ? Temp_Param_Set / 10 % 10 : SEG_OFF;
		Seg_Buf[7] = Temp_Param_Set % 10;
		break;
	case 2:                                         /* A    3.25 */
		Seg_Buf[0] = SEG_A;
		Seg_Buf[5] = Dac_Voltage_100x / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6] = Dac_Voltage_100x / 10 % 10;
		Seg_Buf[7] = Dac_Voltage_100x % 10;
		break;
	}
}

void Led_Proc(void)
{
	ucLed[0] = (Dac_Mode == 0);                     /* L1：模式 1 */
	ucLed[1] = (Seg_Disp_Mode == 0);                /* L2：温度界面 */
	ucLed[2] = (Seg_Disp_Mode == 1);                /* L3：参数界面 */
	ucLed[3] = (Seg_Disp_Mode == 2);                /* L4：DAC 输出界面 */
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
	Temp_Slow_Down++;
	Dac_Slow_Down++;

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
	System_Init();                  /* 第一句：关 LED/蜂鸣器/继电器 */

	rd_temperature();               /* 先启动一次转换，避开上电 85℃ */
	Delay750ms();

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Temp_Proc();
		Dac_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
