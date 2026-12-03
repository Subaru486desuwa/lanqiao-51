/*
 * ============================================================
 *  第十三届蓝桥杯单片机 省赛（第一场）—— 温度与时间控制继电器
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51
 *
 *  功能概述：
 *    DS18B20 测温、DS1302 走时；数码管 3 个界面
 *      U1 温度（保留 1 位小数）  U2 时间（时-分，按住 S17 显示分-秒）  U3 温度参数
 *    继电器两种工作模式（S13 切换）：
 *      温度控制：温度 > 温度参数 吸合，否则断开
 *      时间控制：整点（分、秒均为 0）吸合 5 秒后断开
 *    LED：L1 整点点亮 5 秒；L2 温度控制模式点亮；L3 继电器吸合时 0.1s 闪烁
 *
 *  跳线：J5 = KBD（矩阵键盘，用到 S12 S13 S16 S17），J13 = IO 模式
 *  资源分配：
 *    定时器1 : 1ms 系统节拍（数码管/LED 扫描、减速、闪烁）
 *    （本题不用 NE555 / 串口 / 超声波，定时器0、定时器2、PCA 空闲）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "ds1302.h"
#include "onewire.h"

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
unsigned char Rtc_Slow_Down = 0;           /* 100ms 读一次时间 */
unsigned int  Temp_Slow_Down = 0;          /* 800ms 读一次温度（12 位转换需 750ms） */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 温度界面 U1  1 时间界面 U2  2 参数界面 U3 */
bit Work_Mode = 0;                         /* 0 温度控制模式  1 时间控制模式 */
bit Show_Min_Sec = 0;                      /* 1：时间界面按住 S17，显示“分-秒” */

idata unsigned char ucRtc[3] = {23, 59, 50};   /* 上电写入的初始时间（便于测试整点） */
unsigned int  Temperature_10x = 0;         /* 温度 ×10，例如 235 = 23.5℃ */
unsigned char Temp_Set = 23;               /* 温度参数 10~99，默认 23℃ */

bit Hour_Flag = 0;                         /* 1：处于整点后的 5 秒内（xx:00:00 ~ xx:00:04） */
bit Relay_On = 0;                          /* 继电器当前状态（L3 跟随它闪烁） */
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
	case 12:                                    /* S12：界面切换 温度 -> 时间 -> 参数 -> 温度 */
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
		break;
	case 13:                                    /* S13：温度控制 <-> 时间控制 */
		Work_Mode = !Work_Mode;
		break;
	case 16:                                    /* S16：参数 +1，仅参数界面有效，上限 99 */
		if (Seg_Disp_Mode == 2 && Temp_Set < 99)
			Temp_Set++;
		break;
	case 17:                                    /* S17：参数 -1，仅参数界面有效，下限 10 */
		if (Seg_Disp_Mode == 2 && Temp_Set > 10)
			Temp_Set--;
		break;
	}

	/* 时间界面：按住 S17 显示分-秒，松开恢复时-分 */
	Show_Min_Sec = (Seg_Disp_Mode == 1) && (Key_Old == 17);
}

/* 100ms 读一次 DS1302；整点后 5 秒内置 Hour_Flag（直接用 RTC 的秒数计 5 秒，不另开计时） */
void Rtc_Proc(void)
{
	if (Rtc_Slow_Down < 100) return;
	Rtc_Slow_Down = 0;

	Read_Rtc(ucRtc);
	Hour_Flag = (ucRtc[1] == 0) && (ucRtc[2] < 5);
}

/* 800ms 读一次 DS18B20（浮点运算放在主循环，不进中断） */
void Temp_Proc(void)
{
	float t;

	if (Temp_Slow_Down < 800) return;
	Temp_Slow_Down = 0;

	t = rd_temperature();
	Temperature_10x = (t > 0) ? (unsigned int)(t * 10) : 0;   /* 题目环境温度为正，负温按 0 处理 */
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

	Seg_Buf[0] = SEG_U;
	Seg_Buf[1] = Seg_Disp_Mode + 1;            /* U1 / U2 / U3 */

	switch (Seg_Disp_Mode)
	{
	case 0:                                     /* U1     23.5 */
		Seg_Buf[5] = (Temperature_10x >= 100) ? Temperature_10x / 100 % 10 : SEG_OFF;
		Seg_Buf[6] = Temperature_10x / 10 % 10;
		Seg_Point[6] = 1;
		Seg_Buf[7] = Temperature_10x % 10;
		break;
	case 1:                                     /* U2 23-59  或  U2 59-58（按住 S17） */
		if (Show_Min_Sec)
		{
			Seg_Buf[3] = ucRtc[1] / 10;
			Seg_Buf[4] = ucRtc[1] % 10;
			Seg_Buf[6] = ucRtc[2] / 10;
			Seg_Buf[7] = ucRtc[2] % 10;
		}
		else
		{
			Seg_Buf[3] = ucRtc[0] / 10;
			Seg_Buf[4] = ucRtc[0] % 10;
			Seg_Buf[6] = ucRtc[1] / 10;
			Seg_Buf[7] = ucRtc[1] % 10;
		}
		Seg_Buf[5] = SEG_LINE;
		break;
	case 2:                                     /* U3       23 */
		Seg_Buf[6] = Temp_Set / 10;
		Seg_Buf[7] = Temp_Set % 10;
		break;
	}
}

void Led_Proc(void)
{
	/* 继电器：两种模式互斥，各自只看自己的条件 */
	if (Work_Mode == 0)
		Relay_On = (Temperature_10x > (unsigned int)Temp_Set * 10);   /* 温度“超过”参数才吸合 */
	else
		Relay_On = Hour_Flag;
	Relay(Relay_On);

	ucLed[0] = Hour_Flag;                       /* L1：整点点亮 5 秒（与工作模式无关） */
	ucLed[1] = (Work_Mode == 0);                /* L2：温度控制模式点亮 */
	ucLed[2] = Relay_On ? Led_Blink : 0;        /* L3：继电器吸合时 0.1s 闪烁，断开立即熄灭 */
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
	Rtc_Slow_Down++;
	Temp_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	if (++Blink_Count >= 100)                   /* 0.1s 翻转 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}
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
	System_Init();                              /* 1. 关 LED/蜂鸣器/继电器 */

	Set_Rtc(ucRtc);                             /* 2. 写初始时间 */

	rd_temperature();                           /* 3. 先启动一次转换，避开上电 85℃ */
	Delay750ms();
	Rtc_Slow_Down  = 100;                       /* 4. 主循环第一圈就读时间和真实温度，再决定继电器 */
	Temp_Slow_Down = 800;

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Rtc_Proc();
		Temp_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
