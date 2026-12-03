/*
 * I2C 驱动：底层函数为竞赛官方提供的代码片段，
 * PCF8591 / AT24C02 的读写函数为自己补充。
 */
#include "iic.h"
#include <intrins.h>

#define DELAY_TIME	5

sbit scl = P2^0;
sbit sda = P2^1;

/* ---------------- 官方提供 ---------------- */
static void I2C_Delay(unsigned char n)
{
	do
	{
		_nop_();_nop_();_nop_();_nop_();_nop_();
		_nop_();_nop_();_nop_();_nop_();_nop_();
		_nop_();_nop_();_nop_();_nop_();_nop_();
	}
	while (n--);
}

void I2CStart(void)
{
	sda = 1;
	scl = 1;
	I2C_Delay(DELAY_TIME);
	sda = 0;
	I2C_Delay(DELAY_TIME);
	scl = 0;
}

void I2CStop(void)
{
	sda = 0;
	scl = 1;
	I2C_Delay(DELAY_TIME);
	sda = 1;
	I2C_Delay(DELAY_TIME);
}

void I2CSendByte(unsigned char byt)
{
	unsigned char i;

	for (i = 0; i < 8; i++)
	{
		scl = 0;
		I2C_Delay(DELAY_TIME);
		if (byt & 0x80)
			sda = 1;
		else
			sda = 0;
		I2C_Delay(DELAY_TIME);
		scl = 1;
		byt <<= 1;
		I2C_Delay(DELAY_TIME);
	}
	scl = 0;
}

unsigned char I2CReceiveByte(void)
{
	unsigned char da = 0;
	unsigned char i;

	for (i = 0; i < 8; i++)
	{
		scl = 1;
		I2C_Delay(DELAY_TIME);
		da <<= 1;
		if (sda)
			da |= 0x01;
		scl = 0;
		I2C_Delay(DELAY_TIME);
	}
	return da;
}

unsigned char I2CWaitAck(void)
{
	unsigned char ackbit;

	scl = 1;
	I2C_Delay(DELAY_TIME);
	ackbit = sda;
	scl = 0;
	I2C_Delay(DELAY_TIME);

	return ackbit;
}

void I2CSendAck(unsigned char ackbit)
{
	scl = 0;
	sda = ackbit;
	I2C_Delay(DELAY_TIME);
	scl = 1;
	I2C_Delay(DELAY_TIME);
	scl = 0;
	sda = 1;
	I2C_Delay(DELAY_TIME);
}

/* ---------------- 自己补充：PCF8591 ---------------- */
unsigned char Ad_Read(unsigned char addr)
{
	unsigned char temp;

	I2CStart();
	I2CSendByte(0x90);           /* 写地址 */
	I2CWaitAck();
	I2CSendByte(addr);           /* 控制字：选通道 */
	I2CWaitAck();

	I2CStart();
	I2CSendByte(0x91);           /* 读地址 */
	I2CWaitAck();
	/*
	 * PCF8591 读出的第 1 个字节是“上一次”转换结果（可能是别的通道），
	 * 第 2 个字节才是本通道的新结果 —— 多通道轮流读时不这样做会串值。
	 */
	temp = I2CReceiveByte();
	I2CSendAck(0);
	temp = I2CReceiveByte();
	I2CSendAck(1);
	I2CStop();

	return temp;
}

void Da_Write(unsigned char dat)
{
	I2CStart();
	I2CSendByte(0x90);
	I2CWaitAck();
	I2CSendByte(0x41);           /* bit6=1：使能 DAC 输出 */
	I2CWaitAck();
	I2CSendByte(dat);
	I2CWaitAck();
	I2CStop();
}

/* ---------------- 自己补充：AT24C02 ---------------- */
void EEPROM_Write(unsigned char *str, unsigned char addr, unsigned char num)
{
	unsigned char i;

	I2CStart();
	I2CSendByte(0xa0);
	I2CWaitAck();
	I2CSendByte(addr);
	I2CWaitAck();
	while (num--)
	{
		I2CSendByte(*str++);
		I2CWaitAck();
	}
	I2CStop();

	for (i = 0; i < 20; i++)     /* 等待内部写周期（≥5ms），约 6~9ms */
		I2C_Delay(255);
}

void EEPROM_Read(unsigned char *str, unsigned char addr, unsigned char num)
{
	I2CStart();
	I2CSendByte(0xa0);
	I2CWaitAck();
	I2CSendByte(addr);
	I2CWaitAck();

	I2CStart();
	I2CSendByte(0xa1);
	I2CWaitAck();
	while (num--)
	{
		*str++ = I2CReceiveByte();
		if (num)
			I2CSendAck(0);
		else
			I2CSendAck(1);
	}
	I2CStop();
}
