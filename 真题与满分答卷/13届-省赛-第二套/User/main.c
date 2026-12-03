/*
 * ============================================================
 *  第十三届蓝桥杯单片机 省赛（第二场）—— 电压控制的超声波测距
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51
 *
 *  功能概述：
 *    PCF8591 AIN3 采集 RB2 电压；电压处于（下限, 上限）之间时启动连续超声波测距，
 *    并按距离由 DAC 输出 1V~5V（≤20cm 1V，≥80cm 5V，中间线性）；未测距时 DAC 输出 0V。
 *    数码管 3 个界面：U 电压（2 位小数） / L 距离（cm，不测距时 AAA） / P 电压上下限（1 位小数）
 *    LED：L1~L3 指示界面；测距启动时 L8 以 0.1s 为间隔闪烁
 *
 *  跳线：J5 = BTN（独立按键 S4~S7），J13 = IO 模式
 *  资源分配：
 *    定时器1 : 1ms 系统节拍（数码管/LED 扫描、减速、闪烁）
 *    PCA     : 超声波回波计时
 *    （本题不用 NE555 / 串口，定时器0、定时器2 空闲）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "iic.h"
#include "ultrasound.h"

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
unsigned char Ad_Slow_Down  = 0;           /* 100ms 采集一次电压 */
unsigned char Ut_Slow_Down  = 0;           /* 200ms 测一次距离 + 刷新 DAC */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 电压界面 U  1 测距界面 L  2 参数界面 P */
unsigned int  Voltage_100x = 0;            /* RB2 电压 ×100，0~500 */
unsigned int  Distance = 0;                /* cm */
bit Measure_Flag = 0;                      /* 1：电压在上下限之间，测距功能启动 */

/* 电压参数（×10）：[0] 上限  [1] 下限。Volt_Set 是参数界面里改的临时值，退出参数界面才生效 */
idata unsigned char Volt_Param[2] = {45, 5};   /* 生效值：上限 4.5V，下限 0.5V */
idata unsigned char Volt_Set[2]   = {45, 5};   /* 临时值 */
unsigned char Set_Index = 0;               /* 0 正在调上限  1 正在调下限 */

bit Led_Blink = 0;                         /* 0.1s 翻转一次 */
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

	switch (Key_Down)
	{
	case 4:                                     /* S4：界面切换 U -> L -> P -> U */
		if (Seg_Disp_Mode == 2)                 /* 退出参数界面：上限 ≥ 下限 才生效，否则本次设置作废 */
		{
			if (Volt_Set[0] >= Volt_Set[1])
			{
				Volt_Param[0] = Volt_Set[0];
				Volt_Param[1] = Volt_Set[1];
			}
		}
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
		if (Seg_Disp_Mode == 2)                 /* 进入参数界面：从生效值开始改，默认选中上限 */
		{
			Volt_Set[0] = Volt_Param[0];
			Volt_Set[1] = Volt_Param[1];
			Set_Index = 0;
		}
		break;
	case 5:                                     /* S5：参数界面下切换 上限 / 下限 */
		if (Seg_Disp_Mode == 2)
			Set_Index ^= 1;
		break;
	case 6:                                     /* S6：+0.5V，5.0 再加回到 0.5 */
		if (Seg_Disp_Mode == 2)
		{
			Volt_Set[Set_Index] += 5;
			if (Volt_Set[Set_Index] > 50)
				Volt_Set[Set_Index] = 5;
		}
		break;
	case 7:                                     /* S7：-0.5V，0.5 再减回到 5.0 */
		if (Seg_Disp_Mode == 2)
		{
			if (Volt_Set[Set_Index] <= 5)
				Volt_Set[Set_Index] = 50;
			else
				Volt_Set[Set_Index] -= 5;
		}
		break;
	}
}

/* 100ms 采集一次 RB2，判断是否启动测距（用生效参数判断，参数界面里的临时值不影响） */
void Ad_Proc(void)
{
	if (Ad_Slow_Down < 100) return;
	Ad_Slow_Down = 0;

	Voltage_100x = Ad_Read(AD_RB2) * 100 / 51;                 /* 255 -> 500 */
	Measure_Flag = (Voltage_100x > (unsigned int)Volt_Param[1] * 10) &&
	               (Voltage_100x < (unsigned int)Volt_Param[0] * 10);
}

/* 200ms：测距（与当前界面无关，只要满足条件就连续测） + DAC 输出 */
void Ut_Proc(void)
{
	unsigned char dac;

	if (Ut_Slow_Down < 200) return;
	Ut_Slow_Down = 0;

	if (Measure_Flag)
	{
		Distance = Ut_Wave_Data();
		if (Distance > 999)                                    /* 显示只有 3 位，超量程按 999 处理 */
			Distance = 999;
		if (Distance <= 20)
			dac = 51;                                          /* 1V */
		else if (Distance >= 80)
			dac = 255;                                         /* 5V */
		else
			dac = 51 + (Distance - 20) * 204 / 60;             /* 20~80cm 线性对应 1~5V */
	}
	else
		dac = 0;                                               /* 未启动测距：0V */
	Da_Write(dac);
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
	case 0:                                     /* U     3.25 */
		Seg_Buf[0] = SEG_U;
		Seg_Buf[5] = Voltage_100x / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6] = Voltage_100x / 10 % 10;
		Seg_Buf[7] = Voltage_100x % 10;
		break;
	case 1:                                     /* L      123（高位熄灭） / L     AAA */
		Seg_Buf[0] = SEG_L;
		if (Measure_Flag)
		{
			Seg_Buf[5] = (Distance >= 100) ? Distance / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = (Distance >= 10) ? Distance / 10 % 10 : SEG_OFF;
			Seg_Buf[7] = Distance % 10;
		}
		else
		{
			Seg_Buf[5] = SEG_A;
			Seg_Buf[6] = SEG_A;
			Seg_Buf[7] = SEG_A;
		}
		break;
	case 2:                                     /* P  4.5 0.5（显示临时值） */
		Seg_Buf[0] = SEG_P;
		Seg_Buf[3] = Volt_Set[0] / 10;
		Seg_Point[3] = 1;
		Seg_Buf[4] = Volt_Set[0] % 10;
		Seg_Buf[6] = Volt_Set[1] / 10;
		Seg_Point[6] = 1;
		Seg_Buf[7] = Volt_Set[1] % 10;
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	for (i = 0; i < 3; i++)
		ucLed[i] = (i == Seg_Disp_Mode);        /* L1/L2/L3：电压/测距/参数界面 */
	ucLed[7] = Measure_Flag ? Led_Blink : 0;    /* L8：测距功能启动时 0.1s 闪烁 */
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
	Ad_Slow_Down++;
	Ut_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	if (++Blink_Count >= 100)                   /* 0.1s 翻转 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}
}

void main(void)
{
	System_Init();                              /* 关 LED/蜂鸣器/继电器 */

	Da_Write(0);                                /* 上电先让 DAC 输出 0V */
	Ad_Slow_Down = 100;                         /* 主循环第一圈就采集电压 */

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Ad_Proc();
		Ut_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
