#ifndef __IIC_H__
#define __IIC_H__

#include <STC15F2K60S2.H>

/* PCF8591 AD 控制字（bit6=1 保持 DAC 输出使能） */
#define AD_LIGHT  0x41   /* AIN1 光敏电阻 RD1 */
#define AD_RB2    0x43   /* AIN3 电位器 RB2   */

/* 读 PCF8591 指定通道，返回 0~255（对应 0~5V）。内部读两次，返回本通道的最新结果 */
unsigned char Ad_Read(unsigned char addr);

/* DAC 输出 0~255（对应 0~5V） */
void Da_Write(unsigned char dat);

/*
 * AT24C02：str 为数据缓冲区，addr 为 EEPROM 内部地址，num 为字节数。
 * 页写限制：一次最多写 8 字节且不能跨 8 字节页边界（addr 取 8 的倍数最省事）。
 */
void EEPROM_Write(unsigned char *str, unsigned char addr, unsigned char num);
void EEPROM_Read(unsigned char *str, unsigned char addr, unsigned char num);

#endif
