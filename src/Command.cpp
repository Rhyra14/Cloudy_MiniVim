#include "Command.hpp"

namespace sjtu {

EditorAction NormalModeParser::Feed(KeyEvent key) {
    //根据传入的key生成Action,在Basic部分中你应该直接调用GenerateMotion
    if (key.code_ == KeyCode::Escape) {
        count_.reset();
        pending_g_ = false;
        return {};
    }


    if (key.code_ == KeyCode::Character) {
        auto value = key.value_;

        if(pending_g_) {
            pending_g_ = false;
            if(value == 'g') return GenerateMotion(Motion::GotoFirst);
            if(value == 'e') return GenerateMotion(Motion::WordEndBackward);
            if(value == 'E') return GenerateMotion(Motion::BigWordEndBackward);
            count_.reset();
            return {};
        }

        const bool is_count_digit = (value >= '1' && value <= '9' || (count_.has_value() && value == '0'));
        if(is_count_digit) {
            const int digit = value - '0';
            const long long current = count_.value_or(0);
            constexpr long long kCountMax = 1000000;
            if(current > (kCountMax - digit) / 10) count_ = kCountMax;
            else count_ = current * 10 + digit;
            return {};
        }

        switch (value) {
        //你需要填写这里
        case 'h': return GenerateMotion(Motion::Left);
        case 'j': return GenerateMotion(Motion::Down);
        case 'k': return GenerateMotion(Motion::Up);
        case 'l': return GenerateMotion(Motion::Right);
        case 'i': return GenerateCommand(ActionKind::InsertBefore);
        case 'a': return GenerateCommand(ActionKind::InsertAfter);
        case ':': return GenerateCommand(ActionKind::EnterCommandLine);
        case '0' : return GenerateMotion(Motion::LineBegin);
        case '^' : return GenerateMotion(Motion::FirstNonBlank);
        case '$' : return GenerateMotion(Motion::LineEnd);
        case 'g' : pending_g_ = true; return {};
        case 'G' : return GenerateMotion(Motion::GotoLast);
        case 'w' : return GenerateMotion(Motion::WordForward);
        case 'b' : return GenerateMotion(Motion::WordBackward);
        case 'e' : return GenerateMotion(Motion::WordEnd);
        case 'W' : return GenerateMotion(Motion::BigWordForward);
        case 'B' : return GenerateMotion(Motion::BigWordBackward);
        case 'E' : return GenerateMotion(Motion::BigWordEnd);
        default:
            break;
        }
        count_.reset();
        return {};
    }

    if(pending_g_) {
        pending_g_ = false;
        count_.reset();
        return {};
    }

    switch (key.code_) {
    case KeyCode::ArrowLeft:
        return GenerateMotion(Motion::Left);
    case KeyCode::ArrowRight:
        return GenerateMotion(Motion::Right);
    case KeyCode::ArrowUp:
        return GenerateMotion(Motion::Up);
    case KeyCode::ArrowDown:
        return GenerateMotion(Motion::Down);
    default:
        count_.reset();
        return {};
    }
    //虽然不要求这些按键,但是我们给你的Terminal.hpp可以处理这些你键盘上的特殊按键并把他们放在了keycode里
    //在Vim中,它们对应着hjkl.

    return {};
}

EditorAction NormalModeParser::ConsumeCount(EditorAction action) {
    action.count_ = count_;
    count_.reset();
    return action;
}

EditorAction NormalModeParser::GenerateMotion(Motion motion) {
    EditorAction action;
    action.kind_ = ActionKind::Move;
    action.motion_ = motion;
    return ConsumeCount(action);
}

EditorAction NormalModeParser::GenerateCommand(ActionKind kind) {
    EditorAction action;
    action.kind_ = kind;
    action.motion_ = std::nullopt;
    return ConsumeCount(action);
}

} // namespace sjtu
