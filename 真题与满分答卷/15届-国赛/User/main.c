/*
 * ============================================================
 *  第十五届蓝桥杯单片机 国赛 —— 智能物流机器人（满分答卷）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述（题面为还原版，不确定之处见 题目.md）：
 *    1. 串口接收目的地坐标 "(x,y)"（0~999cm）：空闲时回 "Got it" 并生效，否则回 "Busy"；
 *       "?" 查询状态：空闲 Idle / 等待 Wait / 运行 Busy；"#" 查询当前坐标。
 *    2. NE555 频率 f 模拟车轮转速：速度 v = 3.14 × R × f / 100 + B（cm/s）。
 *    3. S4 启动：机器人从当前坐标沿直线以速度 v 向目的地移动，到达后回到空闲。
 *    4. 运行中超声波检测到前方 < 30cm 有障碍 -> 等待（停止移动）；障碍消失后按 S4 继续。
 *    5. 三个界面：坐标 L / 速度 E / 参数 P（R 轮径系数、B 速度补偿，退出参数界面才生效）。
 *    6. 光敏电阻判断昼夜 -> L2；运行时继电器吸合；到达目的地 L3 点亮 3s。
 *
 *  跳线：J5 = KBD（矩阵键盘，S4 S5 S8 S9 S12 S13）；J13 P34 ↔ SIGNAL（NE555）
 *  资源：定时器0 计数器测 NE555；定时器1 1ms 节拍；定时器2 串口 9600；PCA 超声波；PCF8591 光敏
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include <stdio.h>
#include <string.h>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "iic.h"
#include "ultrasound.h"
#include "uart.h"

#define STATE_IDLE   0                     /* 空闲 */
#define STATE_WAIT   1                     /* 等待（遇障碍停止） */
#define STATE_RUN    2                     /* 运行 */

#define OBSTACLE_CM  30                    /* 障碍判定距离：< 30cm */
#define DARK_AD      50                    /* 光敏 AD < 50 判为"夜间"（阈值按实际板子调整） */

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
unsigned char Data_Slow_Down = 0;          /* 100ms：速度、光敏 */
unsigned char Move_Slow_Down = 0;          /* 100ms：坐标推进 */
unsigned char Ut_Slow_Down = 0;            /* 200ms：超声波 */

/* ======================= 界面 / 状态 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 坐标 1 速度 2 参数 */
unsigned char Run_State = STATE_IDLE;
unsigned char Para_Index = 0;              /* 参数界面当前调整：0 R，1 B */

/* ======================= 参数 ======================= */
unsigned char Para_R_10x = 10;             /* 生效值：R × 10，1.0~2.0 -> 10~20 */
signed char   Para_B = 0;                  /* 生效值：B，-90~90，步进 5 */
unsigned char Set_R_10x = 10;              /* 参数界面里修改的临时值 */
signed char   Set_B = 0;

/* ======================= 频率 / 速度 ======================= */
unsigned int  Time_1s = 0;
unsigned int  Freq_Gate = 0;               /* 中断里写 */
bit Freq_Update = 0;
unsigned int  Freq = 0;                    /* 主循环副本（Hz） */
unsigned int  Speed_10x = 0;               /* 速度 × 10（cm/s） */

/* ======================= 坐标 / 运动 ======================= */
idata unsigned int Cur_X = 0, Cur_Y = 0;   /* 当前坐标（cm，整数，用于显示/串口） */
idata unsigned int Start_X = 0, Start_Y = 0; /* 本次出发点 */
idata unsigned int Dest_X = 0, Dest_Y = 0;   /* 目的地 */
bit Dest_Valid = 0;                        /* 收到新的目的地、尚未出发 */
idata float Dir_X = 0, Dir_Y = 0;          /* 目的地 - 出发点（运动相关变量较多，放 idata 省 DATA 区） */
idata float Path_Len = 0;                  /* 直线路程（cm） */
idata float Path_Done = 0;                 /* 已走路程（cm） */

/* ======================= 传感器 ======================= */
unsigned int  Distance = 999;              /* 超声波距离（cm） */
unsigned char Light_Ad = 0;
bit Night_Flag = 0;

/* ======================= LED 计时 ======================= */
bit Led_Blink = 0;                         /* 0.1s 翻转 */
unsigned char Blink_Count = 0;
bit Arrive_Start = 0;                      /* 主循环置 1：到达目的地，开始 3s 计时 */
unsigned int  Arrive_Time = 0;             /* 只在中断里读写 */
bit L3_On = 0;                             /* 中断里给出：3s 内为 1 */

/* ======================= 串口接收（超时断帧） ======================= */
idata unsigned char Uart_Buf[16] = {0};
unsigned char Uart_Index = 0;
unsigned char Uart_Tick = 0;
bit Uart_Rx_Flag = 0;
idata unsigned int Rx_X = 0, Rx_Y = 0;     /* 解析出的坐标 */

/* ============================================================
 * 工具函数
 * ============================================================ */
/* 把 num 右对齐显示在 Seg_Buf[first..last]，高位 0 熄灭，个位始终显示；返回最高位位置 */
unsigned char Seg_Show_Num(unsigned int num, unsigned char first, unsigned char last)
{
	unsigned char i = last;

	Seg_Buf[i] = num % 10;
	num /= 10;
	while (num && i > first)
	{
		i--;
		Seg_Buf[i] = num % 10;
		num /= 10;
	}
	return i;
}

/* 牛顿迭代求平方根（避免依赖 math.h 的 sqrt，x 最大约 2×10^6） */
float Sqrt_F(float x)
{
	float r;
	unsigned char i;

	if (x <= 0)
		return 0;
	r = x;
	for (i = 0; i < 25; i++)
		r = (r + x / r) / 2;
	return r;
}

/* 出发：记录起点、方向和总路程 */
void Start_Run(void)
{
	Start_X = Cur_X;
	Start_Y = Cur_Y;
	Dir_X = (float)Dest_X - (float)Start_X;
	Dir_Y = (float)Dest_Y - (float)Start_Y;
	Path_Len = Sqrt_F(Dir_X * Dir_X + Dir_Y * Dir_Y);
	Path_Done = 0;
	Dest_Valid = 0;                          /* 目的地已被使用 */
	Run_State = STATE_RUN;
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
	case 4:                                      /* S4 启动 / 继续 */
		if (Run_State == STATE_IDLE && Dest_Valid)
			Start_Run();
		else if (Run_State == STATE_WAIT && Distance >= OBSTACLE_CM)
			Run_State = STATE_RUN;               /* 障碍已移除才能继续 */
		break;
	case 5:                                      /* S5 坐标复位：仅空闲状态有效 */
		if (Run_State == STATE_IDLE)
		{
			Cur_X = 0;
			Cur_Y = 0;
		}
		break;
	case 8:                                      /* S8 界面：坐标→速度→参数→坐标 */
		if (Seg_Disp_Mode == 2)                  /* 退出参数界面：参数生效 */
		{
			Para_R_10x = Set_R_10x;
			Para_B     = Set_B;
		}
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
		if (Seg_Disp_Mode == 2)                  /* 进入参数界面：载入当前值，默认调 R */
		{
			Set_R_10x  = Para_R_10x;
			Set_B      = Para_B;
			Para_Index = 0;
		}
		break;
	case 9:                                      /* S9 参数选择：仅参数界面 */
		if (Seg_Disp_Mode == 2)
			Para_Index ^= 1;
		break;
	case 12:                                     /* S12 加 */
		if (Seg_Disp_Mode == 2)
		{
			if (Para_Index == 0)
			{
				if (Set_R_10x < 20) Set_R_10x++;
			}
			else
			{
				if (Set_B < 90) Set_B += 5;
			}
		}
		break;
	case 13:                                     /* S13 减 */
		if (Seg_Disp_Mode == 2)
		{
			if (Para_Index == 0)
			{
				if (Set_R_10x > 10) Set_R_10x--;
			}
			else
			{
				if (Set_B > -90) Set_B -= 5;
			}
		}
		break;
	}
}

/* 频率 -> 速度，光敏 -> 昼夜（100ms） */
void Data_Proc(void)
{
	float v;

	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	if (Freq_Update)
	{
		Freq_Update = 0;
		Freq = Freq_Gate;
	}

	/* v×10 = 3.14 × (R×10) × f / 100 + B × 10；结果为负按 0 处理 */
	v = 3.14 * Para_R_10x * Freq / 100.0 + Para_B * 10;
	Speed_10x = (v > 0) ? (unsigned int)v : 0;

	Light_Ad = Ad_Read(AD_LIGHT);
	Night_Flag = (Light_Ad < DARK_AD);
}

/* 超声波障碍检测（200ms，只在运行/等待时测量，测量最长阻塞约 65ms） */
void Ut_Proc(void)
{
	if (Ut_Slow_Down < 200) return;
	Ut_Slow_Down = 0;

	if (Run_State == STATE_IDLE)
		return;
	Distance = Ut_Wave_Data();
	if (Run_State == STATE_RUN && Distance < OBSTACLE_CM)
		Run_State = STATE_WAIT;
}

/* 坐标推进（100ms）：沿直线按 v 前进，已走路程 / 总路程 线性插值 */
void Move_Proc(void)
{
	float k;

	if (Move_Slow_Down < 100) return;
	Move_Slow_Down = 0;

	if (Run_State != STATE_RUN)
		return;

	Path_Done += Speed_10x / 100.0;              /* v(cm/s) × 0.1s = Speed_10x / 10 × 0.1 */
	if (Path_Done >= Path_Len)                   /* 到达 */
	{
		Cur_X = Dest_X;
		Cur_Y = Dest_Y;
		Run_State = STATE_IDLE;
		Arrive_Start = 1;
	}
	else
	{
		k = Path_Done / Path_Len;
		Cur_X = (unsigned int)(Start_X + Dir_X * k + 0.5);
		Cur_Y = (unsigned int)(Start_Y + Dir_Y * k + 0.5);
	}
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int  x, y;
	unsigned char b;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                      /* 坐标界面：L 12-345 */
		Seg_Buf[0] = SEG_L;
		if (Run_State == STATE_IDLE)             /* 空闲：当前坐标 */
		{
			x = Cur_X;
			y = Cur_Y;
		}
		else                                     /* 运行/等待：目的地坐标 */
		{
			x = Dest_X;
			y = Dest_Y;
		}
		Seg_Show_Num(x, 1, 3);
		Seg_Buf[4] = SEG_LINE;
		Seg_Show_Num(y, 5, 7);
		break;
	case 1:                                      /* 速度界面 */
		Seg_Buf[0] = SEG_E;
		if (Run_State == STATE_RUN)              /* E1  123.4 */
		{
			Seg_Buf[1] = 1;
			Seg_Show_Num(Speed_10x, 3, 7);
			Seg_Buf[6] = Speed_10x / 10 % 10;    /* 至少显示 "0.0" */
			Seg_Point[6] = 1;
		}
		else if (Run_State == STATE_IDLE)        /* E2 ----- */
		{
			Seg_Buf[1] = 2;
			for (i = 3; i < 8; i++)
				Seg_Buf[i] = SEG_LINE;
		}
		else                                     /* E3    25：等待时显示障碍距离 */
		{
			Seg_Buf[1] = 3;
			Seg_Show_Num(Distance, 3, 7);
		}
		break;
	case 2:                                      /* 参数界面：P 1.5 -15 */
		Seg_Buf[0] = SEG_P;
		Seg_Buf[2] = Set_R_10x / 10;
		Seg_Point[2] = 1;
		Seg_Buf[3] = Set_R_10x % 10;
		b = (Set_B < 0) ? (unsigned char)(-Set_B) : (unsigned char)Set_B;
		i = Seg_Show_Num(b, 6, 7);
		if (Set_B < 0)
			Seg_Buf[i - 1] = SEG_LINE;
		break;
	}
}

void Led_Proc(void)
{
	if (Run_State == STATE_RUN)                  /* L1：运行点亮，等待 0.1s 闪烁，空闲熄灭 */
		ucLed[0] = 1;
	else if (Run_State == STATE_WAIT)
		ucLed[0] = Led_Blink;
	else
		ucLed[0] = 0;
	ucLed[1] = Night_Flag;                       /* L2：夜间（光线暗）点亮 */
	ucLed[2] = L3_On;                            /* L3：到达目的地后点亮 3s */

	Relay(Run_State == STATE_RUN);               /* 运行时继电器吸合 */
}

/* 串口发送字符串 / 无符号整数（不用 printf：库函数占用 DATA 区较多，本题变量多容易溢出） */
void Uart_Send_String(char *str)
{
	while (*str)
		putchar(*str++);
}

void Uart_Send_Num(unsigned int num)
{
	idata char buf[6];
	unsigned char i = 0;

	do
	{
		buf[i++] = '0' + num % 10;
		num /= 10;
	} while (num);
	while (i)
		putchar(buf[--i]);
}

/* 解析 "(x,y)"，x、y 为 1~3 位十进制整数（0~999）；成功返回 1 */
unsigned char Parse_Coord(unsigned char *s, unsigned char len)
{
	unsigned char i = 0, n;
	unsigned int  v[2];
	unsigned char k;

	if (len < 5 || s[i++] != '(')
		return 0;
	for (k = 0; k < 2; k++)
	{
		v[k] = 0;
		n = 0;
		while (i < len && s[i] >= '0' && s[i] <= '9' && n < 4)
		{
			v[k] = v[k] * 10 + (s[i] - '0');
			i++;
			n++;
		}
		if (n == 0 || n > 3)
			return 0;
		if (i >= len || s[i++] != (k == 0 ? ',' : ')'))
			return 0;
	}
	if (i != len)
		return 0;
	Rx_X = v[0];
	Rx_Y = v[1];
	return 1;
}

void Uart_Proc(void)
{
	unsigned char len;

	if (Uart_Index == 0) return;
	if (Uart_Tick < 10) return;                  /* 10ms 没有新字节 -> 一帧结束 */

	ES = 0;
	len = Uart_Index;
	while (len && (Uart_Buf[len - 1] == '\r' || Uart_Buf[len - 1] == '\n'))
		len--;                                   /* 兼容串口助手自动加的回车换行 */

	if (len == 1 && Uart_Buf[0] == '?')          /* 状态查询 */
	{
		if (Run_State == STATE_IDLE)
			Uart_Send_String("Idle\r\n");
		else if (Run_State == STATE_WAIT)
			Uart_Send_String("Wait\r\n");
		else
			Uart_Send_String("Busy\r\n");
	}
	else if (len == 1 && Uart_Buf[0] == '#')     /* 当前坐标查询 */
	{
		Uart_Send_String("(");
		Uart_Send_Num(Cur_X);
		Uart_Send_String(",");
		Uart_Send_Num(Cur_Y);
		Uart_Send_String(")\r\n");
	}
	else if (Parse_Coord(Uart_Buf, len))         /* 目的地坐标 */
	{
		if (Run_State == STATE_IDLE)
		{
			Dest_X = Rx_X;
			Dest_Y = Rx_Y;
			Dest_Valid = 1;
			Uart_Send_String("Got it\r\n");
		}
		else
			Uart_Send_String("Busy\r\n");
	}
	else
		Uart_Send_String("Error\r\n");

	memset(Uart_Buf, 0, sizeof(Uart_Buf));
	Uart_Index = 0;
	Uart_Rx_Flag = 0;
	ES = 1;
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
	Move_Slow_Down++;
	if (Ut_Slow_Down < 255) Ut_Slow_Down++;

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

	if (++Blink_Count >= 100)                   /* 0.1s 闪烁节拍 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}

	if (Arrive_Start)                           /* 到达后 L3 点亮 3s */
	{
		Arrive_Start = 0;
		Arrive_Time = 3000;
	}
	if (Arrive_Time)
		Arrive_Time--;
	L3_On = (Arrive_Time != 0);

	if (Uart_Rx_Flag && Uart_Tick < 255) Uart_Tick++;
}

void Uart1_Isr(void) interrupt 4
{
	if (RI)
	{
		RI = 0;
		Uart_Rx_Flag = 1;
		Uart_Tick = 0;
		if (Uart_Index < sizeof(Uart_Buf) - 1)
			Uart_Buf[Uart_Index++] = SBUF;
	}
}

void main(void)
{
	System_Init();

	Timer0_Init();
	Timer1_Init();
	Uart1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Ut_Proc();
		Move_Proc();
		Seg_Proc();
		Led_Proc();
		Uart_Proc();
	}
}
