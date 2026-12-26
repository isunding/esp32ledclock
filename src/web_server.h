#pragma once
#include "config.h"

// 注册路由并启动 HTTP 服务（只调用一次）
void webBegin();
// 主循环调用：处理 HTTP 请求与配网 DNS
void webLoop();
// 进入/退出配网热点模式（开启/关闭强制门户 DNS）
void webStartPortal();
void webStopPortal();
bool webPortalActive();