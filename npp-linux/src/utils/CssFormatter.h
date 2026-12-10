#pragma once

#include <string>

// 单遍流式 CSS 美化器（2 空格缩进）：
//  - O(N) 线性扫描，零第三方依赖；
//  - 区分选择器伪类（:hover / ::before）与属性声明冒号（color: #fff;）；
//  - 完整保留字符串、url(...) 与块注释（多行注释自动对齐）；
//  - 只重排空白与缩进，保证“去掉空白后内容逐字节一致”。
namespace CssFormatter {

std::string format(const std::string& utf8, int baseIndentSpaces = 0);

} // namespace CssFormatter
