#pragma once

#include <string>

// 单遍流式 JavaScript 美化器（2 空格缩进）：
//  - O(N) 线性扫描，零第三方依赖；
//  - 完整保留单/双引号字符串、模板字符串（含嵌套 ${...}）、正则字面量及注释；
//  - 只重排空白与缩进，保证“去掉空白后内容逐字节一致”。
namespace JsFormatter {

std::string format(const std::string& utf8, int baseIndentSpaces = 0);

} // namespace JsFormatter
