#pragma once

#include <string>

// 单遍流式 HTML 美化器（2 空格缩进）：
//  - O(N) 线性扫描，零第三方依赖；
//  - 正确处理 void 标签、自闭合标签、注释、<!DOCTYPE>、<pre>/<textarea> 原始空白；
//  - <script> 内联脚本委托给 JsFormatter；
//  - 只重排空白与缩进，保证“去掉空白后内容逐字节一致”。
namespace HtmlFormatter {

std::string format(const std::string& utf8);

} // namespace HtmlFormatter
