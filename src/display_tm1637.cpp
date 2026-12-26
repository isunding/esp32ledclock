#include "display_tm1637.h"

const uint8_t TM_SEG_DIGITS[10] = {
  0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
};

#ifndef TM_BIT_DELAY_US
#define TM_BIT_DELAY_US 5
#endif
#ifndef TM_BYTE_GAP_US
// 字节间间隔：实测这块模块（5V 供电）在字节紧挨着发时全部 NACK，加 500µs 间隔后 ACK 全 1。
// 每次刷新 6 字节才多 3ms，可忽略。
#define TM_BYTE_GAP_US 500
#endif
static const uint16_t BIT_DELAY_US = TM_BIT_DELAY_US;

void Tm1637::begin(uint8_t clkPin, uint8_t dioPin) {
  clkPin_ = clkPin;
  dioPin_ = dioPin;
  pinMode(clkPin_, OUTPUT);
  pinMode(dioPin_, OUTPUT);
  digitalWrite(clkPin_, HIGH);
  digitalWrite(dioPin_, HIGH);
  setBrightness(5);
}

void Tm1637::start() {
  digitalWrite(dioPin_, HIGH);
  digitalWrite(clkPin_, HIGH);
  delayMicroseconds(BIT_DELAY_US);
  digitalWrite(dioPin_, LOW);
  delayMicroseconds(BIT_DELAY_US);
}

void Tm1637::stop() {
  digitalWrite(clkPin_, LOW);
  delayMicroseconds(BIT_DELAY_US);
  digitalWrite(dioPin_, LOW);
  delayMicroseconds(BIT_DELAY_US);
  digitalWrite(clkPin_, HIGH);
  delayMicroseconds(BIT_DELAY_US);
  digitalWrite(dioPin_, HIGH);
  delayMicroseconds(BIT_DELAY_US);
}

bool Tm1637::writeByte(uint8_t b) {
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(clkPin_, LOW);
    digitalWrite(dioPin_, (b & 0x01) ? HIGH : LOW);
    delayMicroseconds(BIT_DELAY_US);
    digitalWrite(clkPin_, HIGH);
    delayMicroseconds(BIT_DELAY_US);
    b >>= 1;
  }
  // ACK：8 位数据发完后，在 CLK 低电平期间释放 DIO，
  // TM1637 应答时会把 DIO 拉低（成熟库都是在第 9 个时钟上升沿之前采样）
  digitalWrite(clkPin_, LOW);
  pinMode(dioPin_, INPUT_PULLUP);
  delayMicroseconds(BIT_DELAY_US > 50 ? BIT_DELAY_US : 50);   // 等上拉把线拉稳
  bool ack = (digitalRead(dioPin_) == LOW);         // 被芯片拉低 = 应答
  digitalWrite(clkPin_, HIGH);                      // 第 9 个时钟脉冲
  delayMicroseconds(5);
  digitalWrite(clkPin_, LOW);
  delayMicroseconds(5);
  pinMode(dioPin_, OUTPUT);
  digitalWrite(dioPin_, HIGH);
  delayMicroseconds(5);
  if (ack) ackOk_++; else ackFail_++;
  if (TM_BYTE_GAP_US) delayMicroseconds(TM_BYTE_GAP_US);
  return ack;
}

void Tm1637::writeCmd(uint8_t cmd) {
  start();
  writeByte(cmd);
  stop();
}

void Tm1637::writeData(const uint8_t* data, uint8_t n) {
  start();
  writeByte(0xC0);            // 地址从 0 开始，自动加一写显示寄存器
  for (uint8_t i = 0; i < n; i++) writeByte(data[i]);
  stop();
  // 每次刷新都重发显示控制命令（开显示 + 当前亮度）。
  // 接触不良/掉线时芯片可能被乱码带进“显示关”状态，只写数据不会再开显示，
  // 必须靠这里重发 0x88|level 才能自行恢复，无需重启。
  writeCmd((uint8_t)(0x88 | level_));
}

void Tm1637::setBrightness(uint8_t level) {
  level_ = level & 0x07;
  writeCmd((uint8_t)(0x88 | level_));   // 开显示 + 固定占空比
}

void Tm1637::showRaw(const uint8_t digits[4]) {
  writeData(digits, 4);
}

void Tm1637::showTime(uint8_t hour, uint8_t minute, bool colonOn) {
  uint8_t d[4];
  d[0] = TM_SEG_DIGITS[hour / 10 % 10];
  d[1] = TM_SEG_DIGITS[hour % 10] | (colonOn ? TM_SEG_COLON : 0);
  d[2] = TM_SEG_DIGITS[minute / 10 % 10];
  d[3] = TM_SEG_DIGITS[minute % 10];
  writeData(d, 4);
}

void Tm1637::showDashes() {
  uint8_t d[4] = {TM_SEG_DASH, TM_SEG_DASH, TM_SEG_DASH, TM_SEG_DASH};
  writeData(d, 4);
}

void Tm1637::clear() {
  uint8_t d[4] = {TM_SEG_BLANK, TM_SEG_BLANK, TM_SEG_BLANK, TM_SEG_BLANK};
  writeData(d, 4);
}