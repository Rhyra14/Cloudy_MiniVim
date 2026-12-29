#include "Editor.hpp"

#include <algorithm>
#include <cctype>
#include <exception>

//以下提示均可用于Basic部分的实现,部分函数在Advanced部分中需要修改
//在该文件中,有些函数我们完整保留了正确的实现,有些函数去掉了一些,其余的完全需要你自己填写
namespace sjtu {

namespace {
//匿名namespace,提供了只给当前文件使用的辅助函数

std::string Trim(std::string value) {
    //去掉字符串两端的空白,保留中间的内容;全部是空白时返回空字符串
    //你可以分别从两端找到第一个非空白字符,注意反向迭代器转回正向迭代器时的边界
    auto left = value.begin();
    while(left != value.end() && std::isspace(static_cast<unsigned char>(*left))) left ++;
    //isspace函数是判断是否为空白字符
    //强制转换为unsigned char可以有效避免中文等特殊字符导致崩溃
    if(left == value.end()) return "";
    auto right = value.rbegin();
    while(right != value.rend() && std::isspace(static_cast<unsigned char>(*right))) right ++;
    return std::string(left, right.base());
    //反向迭代器的.base()返回的是当前所指元素的下一个
    //而string()的范围构造区间是左闭右开的 所以刚好
}

//判断是否为ASCII可打印字符,Tab由插入模式另外处理
bool IsPrintable(char value) { return value >= 0x20U && value < 0x7FU; }

} // namespace

//用path初始化文件缓冲区,Terminal构造时会准备好终端输入环境
Editor::Editor(const std::filesystem::path& path) : buffer_(path), terminal_() {}

void Editor::Run() {
    //每轮先刷新画面,再读取并处理一个按键;退出循环后清屏
    while (running_) {
        RefreshScreen();
        ProcessKey(terminal_.ReadKey());
    }
    terminal_.ClearScreen();
}

//返回编辑器是否还需要继续运行
bool Editor::IsRunning() const noexcept { return running_; }

void Editor::RefreshScreen() {
    //1. 获取终端大小(GetScreenSize),更新窗口可显示的范围,并让光标落在可见区域内
    //2. 把当前模式、命令和提示打包成RenderState
    //3. 让Renderer生成一帧字符串,再交给Terminal输出
    //这里是你唯一需要调用Terminal中的接口的地方,请调用WriteOutput
    ScreenSize size = terminal_.GetScreenSize();
    window_.Resize(size);
    window_.EnsureCursorVisible(buffer_);

    RenderState state;
    state.mode_ = mode_;
    state.command_ = command_;
    state.message_ = message_;

    std::string frame = renderer_.Render(buffer_, window_, state);
    terminal_.WriteOutput(frame);
}

void Editor::ProcessKey(KeyEvent key) {
    //1. (可选)先处理所有模式都能使用的Ctrl-Q,用于紧急退出
    //2. 按当前模式分发给命令行或插入模式的处理函数
    //3. Normal模式下清除旧提示,将按键交给parser,再执行生成的Action
    if(key.IsControl('Q')) {
        running_ = false;
        return ;
    }

    if(mode_ == Mode::Normal) {
        message_.clear();
        auto action = normal_parser_.Feed(key);
        if(action.kind_ != ActionKind::None) Execute(action);
    } else if(mode_ == Mode::Insert) {
        HandleInsert(key);
    } else if(mode_ == Mode::CommandLine) {
        HandleCommandLine(key);
    }
}

void Editor::Execute(const EditorAction& action) {
    //根据Action的种类调用对应模块
    switch (action.kind_) {
    case ActionKind::None:
        return;
    case ActionKind::Move:
        //交给Window吧
        if(action.motion_.value() == Motion::GotoFirst || action.motion_.value() == Motion::GotoLast) {
            window_.GotoLine(buffer_, action.motion_.value() == Motion::GotoFirst, action.count_);
        } else {
            window_.ApplyMotion(buffer_, action.motion_.value(), static_cast<std::size_t>(action.count_.value_or(1)));
        }
        return;
    case ActionKind::InsertBefore:
        //进入InsertMode,Editor自己就有对应方法
        EnterInsert(window_.GetCursor());
        return;
    case ActionKind::InsertAfter: {
        //从当前Char之后进入InsertMode
        //特判:如果Buffer表示当前Cursor所在的行是空的怎么办?
        Position pos = window_.GetCursor();
        const std::string& line = buffer_.GetLineAt(pos.row_);
        if(!line.empty()) pos.column_ += 1;
        EnterInsert(pos);
        return;
    }
    case ActionKind::EnterCommandLine:
        //进入Command Mode
        //记得清空当前的message之类的遗留状态
        mode_ = Mode::CommandLine;
        command_.clear();
        message_.clear();
        return;
    }
}

//Insert模式下Editor对于KeyEvent的处理.
void Editor::HandleInsert(KeyEvent key) {
    //在该函数中你需要同时照顾Buffer和Window的状态
    //1. 若是Escape退出插入模式
    //2. Enter在光标处分行,光标移动到新行开头
    //3. Backspace删除前一个字符;若在行首且不是第一行,则与上一行合并
    //4. 可打印字符和Tab插入当前位置,光标向后移动一列
    //修改内容后记得同步Window中的光标,插入模式允许光标位于line.size()
    if(key.code_ == KeyCode::Escape) {
        LeaveInsert();
        return ;
    }
    Position pos = window_.GetCursor();
    if(key.code_ == KeyCode::Enter) {
        buffer_.SplitLine(pos.row_, pos.column_);
        pos.row_ += 1;
        pos.column_ = 0;
        window_.SetCursor(buffer_, pos, true);
    } else if(key.code_ == KeyCode::Backspace) {
        if(pos.column_ > 0) {
            buffer_.EraseCharacter(pos.row_, pos.column_ - 1);
            pos.column_ -= 1;
            window_.SetCursor(buffer_, pos, true);
        } else if(pos.row_ > 0) {
            std::size_t pre_len = buffer_.GetLineAt(pos.row_ - 1).size();
            buffer_.JoinLine(pos.row_ - 1);
            pos.row_ -= 1;
            pos.column_ = pre_len;
            window_.SetCursor(buffer_, pos, true);
        }
    } else if(key.code_ == KeyCode::Character) {
        if(IsPrintable(key.value_) || key.value_ == '\t') {
            buffer_.InsertCharacter(pos.row_, pos.column_, key.value_);
            pos.column_ += 1;
            window_.SetCursor(buffer_, pos, true);
        }
    }
}
void Editor::EnterInsert(Position position) {
    //切换到Insert模式,设置插入位置并清除旧提示;允许光标停在行尾字符之后
    mode_ = Mode::Insert;
    message_.clear();
    window_.SetCursor(buffer_, position, true);
}

void Editor::LeaveInsert() {
    //从插入位置回到Normal模式的字符位置:不在行首时先左移一列,再限制光标范围
    Position pos = window_.GetCursor();
    if(pos.column_ > 0) pos.column_ -= 1;
    mode_ = Mode::Normal;
    window_.SetCursor(buffer_, pos, false);
}

void Editor::HandleCommandLine(KeyEvent key) {
    //命令内容保存在command_中,不修改Buffer
    //Escape取消命令,Enter执行命令,Backspace/Delete删除末尾字符,可打印字符追加到末尾
    //注意空命令不能再删除字符
    if(key.code_ == KeyCode::Escape) LeaveCommandLine();
    else if(key.code_ == KeyCode::Enter) ExecuteCommandLine();
    else if(key.code_ == KeyCode::Backspace || key.code_ == KeyCode::Delete) {
        if(!command_.empty()) command_.pop_back();
    } else if(key.code_ == KeyCode::Character) {
        if(IsPrintable(key.value_)) command_ += key.value_;
    }
}

void Editor::ExecuteCommandLine() {
    //1. 保存去掉首尾空白后的命令(用trim),再退出命令行模式,因为退出会清空command_
    //2. 空命令直接返回,否则按第一个空格或Tab拆成命令名和参数
    //3. 在Basic部分中你会发现最后命令就一个命令名,直接根据要求的命令名执行
    //4. 无法识别的命令写入message_,供下一次刷新显示
    std::string real_cmd = Trim(command_);
    LeaveCommandLine();
    if(real_cmd.empty()) return ;
    std::size_t pos = real_cmd.find_first_of(" \t"); // find_first_of 是找字符串集里面的任意一个字符
    std::string op = real_cmd.substr(0, pos);
    std::string arg;
    if(pos == std::string::npos) arg = "";
    else arg = Trim(real_cmd.substr(pos+1));
    if(op == "wq") {
        if(SaveBuffer(arg)) running_ = false;
    } else if(op == "q!" || op == "quit!") {
        running_ = false;
    } else message_ = "Unknown command: " + op;
}

void Editor::LeaveCommandLine() {
    //恢复Normal模式并清空正在输入的命令
    mode_ = Mode::Normal;
    command_.clear();
}


bool Editor::SaveBuffer(const std::filesystem::path& path) {
    //1. path为空时调用Save,否则调用SaveAs
    //2. 捕获保存时的异常,把错误写入message_并返回false
    //3. 成功后生成包含文件名和行数的提示,返回true,供wq判断是否可以退出
    try {
        if(path.empty()) buffer_.Save();
        else buffer_.SaveAs(path);
        std::string filename = buffer_.GetDisplayName();
        std::size_t line = buffer_.GetLineCount();
        message_ = "\"" + filename + "\" " + std::to_string(line) + "L written";
        return true;
    } catch (const std::exception& e) {
        message_ = e.what();
        return false;
    }
}

} // namespace sjtu
