#include "Window.hpp"
#include "TextLayout.hpp"

#include <limits>
#include <algorithm>
#include <cctype>
#include <optional>
#include <vector>
//cctype提供isprint判断函数->是否是可打印字符

namespace sjtu {

namespace {

bool IsWordSpace(char value) {
    return value == ' ' || value == '\t';
}

int WordClass(char value) {
    if(IsWordSpace(value)) return 0;
    if(std::isalnum(static_cast<unsigned char>(value)) || value == '_') return 1;
    return 2;
}

bool PositionLess(const Position& a, const Position& b) {
    if(a.row_ != b.row_) return a.row_ < b.row_;
    return a.column_ < b.column_;
}

std::vector<Position> CollectWordStarts(const Buffer& buffer, bool big) {
    std::vector<Position> result;
    for(std::size_t row = 0; row < buffer.GetLineCount(); row ++) {
        const std::string& line = buffer.GetLineAt(row);
        if(line.empty()) {
            result.push_back({row, 0}); // 空行整体算一个 word
            continue;
        }
        for(std::size_t column = 0; column < line.size(); column ++) {
            const char value = line[column];
            if(IsWordSpace(value)) continue;
            const bool start = column == 0 || IsWordSpace(line[column - 1]) ||
                               (!big && WordClass(value) != WordClass(line[column - 1]));
            if(start) result.push_back({row, column});
        }
    }
    return result;
}

std::vector<Position> CollectWordEnds(const Buffer& buffer, bool big, bool include_empty) {
    std::vector<Position> result;
    for(std::size_t row = 0; row < buffer.GetLineCount(); row ++) {
        const std::string& line = buffer.GetLineAt(row);
        if(line.empty()) {
            if(include_empty) result.push_back({row, 0});
            continue;
        }
        for(std::size_t column = 0; column < line.size(); column ++) {
            const char value = line[column];
            if(IsWordSpace(value)) continue;
            const bool end = column + 1 == line.size() || IsWordSpace(line[column + 1]) ||
                             (!big && WordClass(value) != WordClass(line[column + 1]));
            if(end) result.push_back({row, column});
        }
    }
    return result;
}

Position FindWordTarget(const Buffer& buffer, Position start, std::size_t count,
                        bool forward, bool end, bool big) {
    if(count == 0) count = 1;
    // e 跳过空行；w/b/ge 把空行当成一个 word
    const bool include_empty = !(forward && end);
    const std::vector<Position> candidates =
        end ? CollectWordEnds(buffer, big, include_empty) : CollectWordStarts(buffer, big);

    auto fallback = [&]() -> Position {
        // 向后找不到：最后一行最后一个字符；向前找不到：第一行第 0 列
        if(!forward) return {0, 0};
        const std::size_t last_row = buffer.GetLineCount() - 1;
        const std::string& line = buffer.GetLineAt(last_row);
        return {last_row, line.empty() ? 0 : line.size() - 1};
    };

    if(candidates.empty()) return fallback();

    if(forward) {
        auto it = std::upper_bound(candidates.begin(), candidates.end(), start, PositionLess);
        if(it == candidates.end()) return fallback();
        const std::size_t index = static_cast<std::size_t>(it - candidates.begin());
        if(count - 1 > candidates.size() - 1 - index) return fallback();
        return candidates[index + count - 1];
    }

    auto it = std::lower_bound(candidates.begin(), candidates.end(), start, PositionLess);
    if(it == candidates.begin()) return fallback();
    const std::size_t index = static_cast<std::size_t>(it - candidates.begin()) - 1;
    if(count - 1 > index) return fallback();
    return candidates[index - (count - 1)];
}

} // namespace


void Window::Resize(ScreenSize terminal_size) {
    //底部留一行给命令或提示,其余作为正文区域;
    //正文行数和列数都至少取1
    //修改视口即可
    if(terminal_size.rows_ > 1) viewport_.rows_ = terminal_size.rows_ - 1;
    else viewport_.rows_ = 1;
    if(terminal_size.columns_ > 0) viewport_.columns_ = terminal_size.columns_;
    else viewport_.columns_ = 1;
}// 搞定viewport的初始化 根据当前的屏幕物理大小去确定可视区域
//下面主要就是cursor_ 和 viewport_ 之间的关系

void Window::ApplyMotion(const Buffer& buffer, Motion motion, std::size_t count) {
    //1. 根据方向调用对应的移动函数,Basic中每次移动一步,在Advanced中你可以改变count/添加别的case
    //2. 将行列限制在Normal模式的合法范围内(Buffer应始终至少有一行)
    //3. 调整视口,让移动后的光标可见(EnsureCursorVisible)
    switch(motion) {    
        case Motion::Left: MoveLeft(buffer, count); break;
        case Motion::Right: MoveRight(buffer, count); break;
        case Motion::Up: MoveUp(buffer, count); break;
        case Motion::Down: MoveDown(buffer, count); break;

        case Motion::LineBegin : MoveToLineBegin(); break;
        case Motion::FirstNonBlank : MoveToFirstNonBlank(buffer); break;
        case Motion::LineEnd : MoveToLineEnd(buffer, count); break;

        case Motion::WordForward : MoveWord(buffer, count, true, false, false); break;
        case Motion::WordBackward : MoveWord(buffer, count, false, false, false); break;
        case Motion::WordEnd : MoveWord(buffer, count, true, true, false); break;
        case Motion::WordEndBackward : MoveWord(buffer, count, false, true, false); break;
        case Motion::BigWordForward : MoveWord(buffer, count, true, false, true); break;
        case Motion::BigWordBackward : MoveWord(buffer, count, false, false, true); break;
        case Motion::BigWordEnd : MoveWord(buffer, count, true, true, true); break;
        case Motion::BigWordEndBackward : MoveWord(buffer, count, false, true, true); break;
    }
    EnsureCursorVisible(buffer);
}

void Window::EnsureCursorVisible(const Buffer& buffer) {
    //1. 光标高于或低于可见区域时,调整top_,使光标刚好进入区域
    //->不管是往上越界 还是 往下越界 都是调整top_
    //2. 把光标的字符下标换算成显示列,再用相同思路调整left_
    //->不管是往左越界 还是 往右越界 都是调整left
    if(cursor_.row_ < viewport_.top_) viewport_.top_ = cursor_.row_;
    else if(cursor_.row_ >= viewport_.top_ + viewport_.rows_) viewport_.top_ = cursor_.row_ - viewport_.rows_ + 1;
    const std::string& line = buffer.GetLineAt(cursor_.row_);
    size_t cur_col = BufferColumnToRenderColumn(line, cursor_.column_);
    if(cur_col < viewport_.left_) viewport_.left_ = cur_col;
    else if(cur_col >= viewport_.left_ + viewport_.columns_) viewport_.left_ = cur_col - viewport_.columns_ + 1;
}

const Position& Window::GetCursor() const {
    //返回当前光标位置的只读引用
    return cursor_;
}

const Viewport& Window::GetViewport() const {
    //返回当前可见区域的只读引用,供Renderer绘制
   return viewport_;
}

void Window::SetCursor(const Buffer& buffer, Position position, bool allow_line_end) {
    //该函数作用是 强制调整cursor_位置到potision
    //注意要同步更新desired_column_ 同时发挥上面一个关键函数的作用 Ensure new cursor_ visible
    //allow_line_end 是用来判断行末的 也就是insert模式(光标在字符之间) 和 normal模式(光标在字符上)
    //1. 先限制行号,再根据该行长度和allow_line_end限制列号
    //2. 用新位置更新上下移动时的目标显示列
    //3. 调整视口,保证光标可见
    size_t max_row = buffer.GetLineCount() - 1;
    size_t max_col;
    size_t target_row = std::min(max_row, position.row_);
    size_t target_col;
    const std::string& line = buffer.GetLineAt(target_row);
    if(allow_line_end) max_col = line.size();
    else {
        if(line.empty()) max_col = 0;
        else max_col = line.size() - 1;
    }
    target_col = std::min(max_col, position.column_);
    cursor_.row_ = target_row;
    cursor_.column_ = target_col;
    desired_column_ = BufferColumnToRenderColumn(line, target_col);
    EnsureCursorVisible(buffer);
}

void Window::GotoLine(const Buffer& buffer, bool first, std::optional<long long> count) {
    const std::size_t line_count = buffer.GetLineCount();
    std::size_t target_row = 0;
    if(count.has_value()) {
        const long long line = std::max<long long>(1, std::min<long long>(*count, static_cast<long long>(line_count)));
        target_row = static_cast<std::size_t>(line - 1);
    } else target_row = first ? 0 : line_count - 1;
    const std::string& line = buffer.GetLineAt(target_row);
    std::size_t column = 0;
    while(column < line.size() && line[column] == ' ') column ++;
    if(!line.empty() && column == line.size()) column = line.size() - 1;
    cursor_.row_ = target_row;
    cursor_.column_ = column;
    desired_column_ = BufferColumnToRenderColumn(line, cursor_.column_);
    EnsureCursorVisible(buffer);
}

//下列是实现四个基本操作
void Window::MoveLeft(const Buffer& buffer, std::size_t count) {
    //向左移动count个字符,最多到行首,并更新目标显示列
    const Position before = cursor_;
    if(count > cursor_.column_) cursor_.column_ = 0;
    else cursor_.column_ -= count;
    if(cursor_.column_ != before.column_) {
        const std::string& line = buffer.GetLineAt(cursor_.row_);
        desired_column_ = BufferColumnToRenderColumn(line, cursor_.column_);
    }
}

void Window::MoveRight(const Buffer& buffer, std::size_t count) {
    //向右移动count个字符,最多到最后一个字符,并更新目标显示列
    const Position before = cursor_;
    const std::string& line = buffer.GetLineAt(cursor_.row_);
    std::size_t max_col = line.empty() ? 0 : line.size() - 1;
    if(cursor_.column_ + count > max_col) cursor_.column_ = max_col;
    else cursor_.column_ += count;
    if(cursor_.column_ != before.column_)
        desired_column_ = BufferColumnToRenderColumn(line, cursor_.column_);
}


void Window::MoveUp(const Buffer& buffer, std::size_t count) {
    //先算目标行,最多到第一行,再将期望的显示列换算成目标行的字符下标
    //经过短行时不要更新desired_screen_column_,这样继续移动到长行时能回到原来的列
    if(cursor_.row_ >= count) cursor_.row_ -= count;
    else cursor_.row_ = 0;
    const std::string& line = buffer.GetLineAt(cursor_.row_);
    std::size_t max_col;
    if(line.empty()) max_col = 0;
    else max_col = line.size() - 1;
    std::size_t target_col = RenderColumnToBufferColumn(line, desired_column_);
    cursor_.column_ = std::min(target_col, max_col);
}

void Window::MoveDown(const Buffer& buffer, std::size_t count) {
    //先算目标行,最多到最后一行,再根据desired_screen_column_寻找目标字符
    //与向上移动一样,保留期望显示列
    std::size_t last_row = buffer.GetLineCount() - 1;
    if(cursor_.row_ + count > last_row) cursor_.row_ = last_row;
    else cursor_.row_ += count;
    const std::string& line = buffer.GetLineAt(cursor_.row_);
    std::size_t target_col = RenderColumnToBufferColumn(line, desired_column_);
    std::size_t max_col;
    if(line.empty()) max_col = 0;
    else max_col = line.size() - 1;
    cursor_.column_ = std::min(target_col, max_col);
}

void Window::MoveToLineBegin() {
    cursor_.column_ = 0;
    desired_column_ = 0;
}

void Window::MoveToFirstNonBlank(const Buffer& buffer) {
    const std::string& line = buffer.GetLineAt(cursor_.row_);
    std::size_t column = 0;
    while(column < line.size() && line[column] == ' ') column ++;
    if(!line.empty() && column == line.size()) column = line.size() - 1;
    cursor_.column_ = column;
    desired_column_ = BufferColumnToRenderColumn(line, cursor_.column_);
}

void Window::MoveToLineEnd(const Buffer& buffer, std::size_t count) {
    if(count == 0) count = 1;
    const std::size_t last_row = buffer.GetLineCount() - 1;
    // 已在最后一行且count>1 : 移动失败, 但cursor仍设为行尾哨兵
    if(cursor_.row_ == last_row && count > 1) {
        desired_column_ = std::numeric_limits<std::size_t>::max();
        return ;
    }
    const std::size_t remaining = last_row - cursor_.row_;
    cursor_.row_ += std::min(remaining, count - 1);
    const std::string& line =  buffer.GetLineAt(cursor_.row_);
    cursor_.column_ = line.empty() ? 0 : line.size() - 1;
    desired_column_ = std::numeric_limits<std::size_t>::max();
}

void Window::MoveWord(const Buffer& buffer, std::size_t count, bool forward, bool end, bool big) {
    const Position target = FindWordTarget(buffer, cursor_, count, forward, end, big);
    cursor_ = target;
    desired_column_ = BufferColumnToRenderColumn(buffer.GetLineAt(cursor_.row_), cursor_.column_);
}

} // namespace sjtu

/*
总结一下Window干的事情
*/