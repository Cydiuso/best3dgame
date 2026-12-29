// Chat in the game (online): Enter opens the input field, Enter sends, Esc cancels. Everyone on the server sees every
// line; "/ki TEXT" additionally goes to the host's AI (Claude Code with the MCP server from tools/mcp), which answers
// in the chat – while it is working on a request, the chat shows "KI überlegt ...".
//
// Network: own lines go to the server with a sequential number and are repeated until it acknowledges them
// (ChatMsg::ackSeq); the server sends the newest lines to everyone (see server/ServerChat.cpp).

#include <algorithm>
#include <cmath>
#include <format>

#include "core/Log.h"
#include "core/Text.h"
#include "game/Game.h"
#include "platform/Keys.h"

namespace {
uint32_t withAlpha(uint32_t rgba, float alpha) { // multiply the opacity of a color (sRGB 0xRRGGBBAA) by alpha 0..1
    return (rgba & 0xFFFFFF00u) | (uint32_t)std::clamp(alpha * (float)(rgba & 0xFF), 0.0f, 255.0f);
}
constexpr float kChatResendSeconds = 0.3f; // send an unacknowledged line again this often
constexpr float kChatShowSeconds = 14.0f;  // a line stays visible this long with the chat closed
constexpr size_t kChatKeep = 40;           // lines in the history
constexpr int    kChatShown = 8;           // lines on the screen
} // namespace

void Game::openChat() {
    chatOpen_ = true;
    chatInput_.clear();
    window_.input().setTextMode(true);
}

void Game::closeChat() {
    chatOpen_ = false;
    chatInput_.clear();
    window_.input().setTextMode(false);
}

void Game::addChatLocal(ChatLine::Kind kind, std::string from, std::string text) {
    chatLines_.push_back({.kind = kind, .from = std::move(from), .text = std::move(text), .at = time_});
    if (chatLines_.size() > kChatKeep) chatLines_.erase(chatLines_.begin());
}

// Returns true if the chat used up Esc in this frame (then do not open the pause menu)
bool Game::updateChat() {
    const Input& input = window_.input();
    if (!options_.chat.empty() && mode_ == Mode::Online && net_.status() == NetClient::Status::Connected && time_ > 2.0f) {
        chatPending_.push_back({++chatSeq_, options_.chat}); // --chat (Tests)
        net_.sendChat(ChatSendMsg{chatSeq_, options_.chat});
        chatSentAt_ = time_;
        options_.chat.clear();
    }
    // Send unacknowledged lines again (packets can get lost)
    if (mode_ == Mode::Online && !chatPending_.empty() && time_ - chatSentAt_ > kChatResendSeconds) {
        for (const auto& [seq, text] : chatPending_) net_.sendChat(ChatSendMsg{seq, text});
        chatSentAt_ = time_;
    }

    if (!input.isKeyHeld(VK_RETURN)) hudEnterHeld_ = false;
    if (!chatOpen_ && screenGraph_.editing()) {
        hudEnterHeld_ = input.isKeyHeld(VK_RETURN);
        return input.wasKeyPressed(VK_ESCAPE);
    }
    if (!chatOpen_) {
        if (input.isMouseCaptured() && !character_.isOpen() && !hudEnterHeld_ && input.wasKeyPressed(VK_RETURN)) {
            if (screenGraph_.requestConfirm(input.wasCodePressed(input::kPadA))) hudEnterHeld_ = input.isKeyHeld(VK_RETURN);
            else openChat();
        }
        return false;
    }
    if ((!input.isMouseCaptured() && !goesOnBehind()) || character_.isOpen()) { // menu open: discard the input
        closeChat();
        return false;
    }
    window_.requestTextInput(); // Linux: text input only while a field is open
    if (input.wasKeyPressed(VK_ESCAPE)) {
        closeChat();
        return true;
    }
    if (input.wasKeyPressed(VK_BACK)) {
        if (input.isKeyHeld(VK_CONTROL)) chatInput_.clear();
        else popLastCodepoint(chatInput_);
    }
    const std::string& typed = input.typedText();
    for (size_t pos = 0; pos < typed.size();) {
        const size_t start = pos;
        const char32_t cp = nextCodepoint(typed, pos);
        if (cp < 0x20 || cp == 0x7F) continue;
        if (chatInput_.size() + (pos - start) > (size_t)kMaxChatBytes) break;
        chatInput_.append(typed, start, pos - start);
    }
    if (input.wasKeyPressed(VK_RETURN)) {
        std::string text = chatInput_;
        closeChat();
        if (text.find_first_not_of(' ') == std::string::npos) return false;
        if (mode_ == Mode::Online) {
            chatPending_.push_back({++chatSeq_, text});
            net_.sendChat(ChatSendMsg{chatSeq_, text});
            chatSentAt_ = time_;
        } else { // local game without a server: only visible here, there is an AI only on a server
            addChatLocal(ChatLine::Kind::Player, playerName(ownId()), text);
            if (text.starts_with("/ki"))
                addChatLocal(ChatLine::Kind::System, "",
                             trKey("The AI only exists on a server (host a game or best3dgame_server)."));
        }
    }
    return false;
}

void Game::onChat(const ChatMsg& msg) {
    std::erase_if(chatPending_, [&](const auto& p) { return p.first <= msg.ackSeq; });
    aiThinking_ = msg.aiThinking;
    for (const ChatLine& l : msg.lines) {
        if (l.id <= lastChatId_) continue; // already shown (the server repeats the newest lines)
        lastChatId_ = l.id;
        logInfo("Chat: {}{}", l.kind == ChatLine::Kind::System ? std::string() : l.from + ": ", l.text);
        addChatLocal(l.kind, l.from, l.text);
    }
}

void Game::resetChat() {
    closeChat();
    chatLines_.clear();
    chatPending_.clear();
    chatSeq_ = 0;
    lastChatId_ = 0;
    aiThinking_ = false;
}

// Bottom left above the messages: the last lines (with the chat closed they fade out after a while), when open the
// input field below them. The AI writes in gold, hints of the server muted
void Game::fillScreenChat() {
    screenChat_.clear();
    if (aiThinking_) {
        const int dots = 1 + (int)std::fmod(time_ * 2.5f, 3.0f);
        screenChat_.push_back({.text = tr("AI") + " " + tr("is thinking") + std::string((size_t)dots, '.'), .name = tr("AI"),
                               .body = tr("is thinking") + std::string((size_t)dots, '.'), .ink = UiColor::kTextDim,
                               .nameInk = UiColor::kAccent});
    }
    for (auto c = chatLines_.rbegin(); c != chatLines_.rend() && screenChat_.size() < (size_t)kChatShown; ++c) {
        ScreenGraph::Frame::Line line{.text = c->from.empty() ? c->text : std::format("{}: {}", c->from, c->text)};
        const float age = time_ - c->at;
        line.alpha = chatOpen_ ? 1.0f : std::clamp((kChatShowSeconds - age) / 1.5f, 0.0f, 1.0f);
        switch (c->kind) {
        case ChatLine::Kind::Ai: line.name = tr("AI:"), line.body = c->text, line.nameInk = UiColor::kAccent, line.ink = 0xF2E2A8FF; break;
        case ChatLine::Kind::System: line.body = trText(c->text), line.ink = UiColor::kTextDim; break; // (the server sends English)
        default: line.name = c->from + ":", line.body = c->text, line.nameInk = UiColor::kOk, line.ink = UiColor::kText; break;
        }
        screenChat_.push_back(std::move(line));
    }
}

void Game::drawChat(float s, float bottom, bool inputOnly) {
    Overlay& o = overlay_;
    const float W = (float)viewWidth();
    const float lh = Overlay::lineHeight(s), pad = 6 * s;
    const float width = std::min(W * 0.42f, 520 * s);
    float y = bottom;

    if (chatOpen_) {
        const float h = lh + 2 * pad;
        y -= h;
        o.rect(8 * s, y, width, h, 0x14100CE0);
        o.outline(8 * s, y, width, h, std::max(1.0f, std::round(s)), UiColor::kAccent);
        // Clip the text right-aligned if it is too long; blinking bar as the cursor
        std::string_view shown = chatInput_;
        const float maxW = width - 2 * pad - 10 * s;
        while (!shown.empty() && Overlay::textWidth(shown, s) > maxW) {
            size_t pos = 0;
            nextCodepoint(shown, pos);
            shown.remove_prefix(pos);
        }
        const float tw = o.text(8 * s + pad, y + pad, shown, UiColor::kText, s);
        if (std::fmod(time_, 1.0f) < 0.55f) o.rect(8 * s + pad + tw + 2 * s, y + pad, std::max(1.0f, s), lh, UiColor::kText);
        if (chatInput_.empty())
            o.text(8 * s + pad + 6 * s, y + pad, tr("Message to everyone  ·  /ki TEXT to the AI"), UiColor::kTextDim, s, false);
        y -= 4 * s;
    }

    if (inputOnly) return; // (a screen rune draws the lines: part 12 keeps only the line where one types)
    // Lines (newest at the bottom), plus "KI überlegt ..." as the last line
    struct Row {
        std::string name, text;
        uint32_t    nameColor, textColor;
        float       alpha;
    };
    std::vector<Row> rows;
    const int first = std::max(0, (int)chatLines_.size() - kChatShown);
    for (int i = first; i < (int)chatLines_.size(); ++i) {
        const ChatEntry& e = chatLines_[(size_t)i];
        const float age = time_ - e.at;
        const float alpha = chatOpen_ ? 1.0f : std::clamp((kChatShowSeconds - age) / 1.5f, 0.0f, 1.0f);
        if (alpha <= 0) continue;
        switch (e.kind) {
        case ChatLine::Kind::Ai: rows.push_back({tr("AI:"), e.text, UiColor::kAccent, 0xF2E2A8FF, alpha}); break;
        case ChatLine::Kind::System: rows.push_back({"", trText(e.text), UiColor::kTextDim, UiColor::kTextDim, alpha}); break; // the server sends English
        default: rows.push_back({e.from + ":", e.text, UiColor::kOk, UiColor::kText, alpha}); break;
        }
    }
    if (aiThinking_) {
        const int dots = 1 + (int)std::fmod(time_ * 2.5f, 3.0f);
        rows.push_back({tr("AI"), tr("is thinking") + std::string((size_t)dots, '.'), UiColor::kAccent,
                        UiColor::kTextDim, 1.0f});
    }
    if (rows.empty()) return;

    // Wrap long lines (at spaces, if necessary in the middle of a word); continuation lines indent under the text
    struct Piece {
        size_t      row;
        float       x;
        std::string text;
        bool        first;
    };
    std::vector<Piece> pieces;
    const float left = 8 * s + pad, right = 8 * s + width - pad, indent = 12 * s;
    for (size_t r = 0; r < rows.size(); ++r) {
        const float nameW = rows[r].name.empty()
                                ? 0.0f
                                : Overlay::textWidth(rows[r].name, s, FontStyle::Bold) + 5 * s;
        std::string_view rest = rows[r].text;
        float x = left + nameW;
        bool first = true;
        while (true) {
            // As many bytes as fit into the line
            size_t fit = 0;
            for (size_t pos = 0; pos < rest.size();) {
                nextCodepoint(rest, pos);
                if (x + Overlay::textWidth(rest.substr(0, pos), s) > right) break;
                fit = pos;
            }
            if (fit >= rest.size()) {
                pieces.push_back({r, x, std::string(rest), first});
                break;
            }
            size_t cut = rest.rfind(' ', fit);
            if (cut == std::string_view::npos || cut == 0) cut = std::max<size_t>(fit, 1);
            pieces.push_back({r, x, std::string(rest.substr(0, cut)), first});
            rest.remove_prefix(cut);
            while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
            if (rest.empty()) break;
            x = left + indent;
            first = false;
        }
    }
    // At most as many screen lines as there used to be chat lines; the oldest drop out at the top
    const size_t maxPieces = (size_t)kChatShown + 2;
    if (pieces.size() > maxPieces) pieces.erase(pieces.begin(), pieces.end() - (std::ptrdiff_t)maxPieces);

    const float rowH = lh + 2 * s;
    y -= (float)pieces.size() * rowH + 2 * pad;
    float boxAlpha = 0;
    for (const Row& r : rows) boxAlpha = std::max(boxAlpha, r.alpha);
    o.rect(8 * s, y, width, (float)pieces.size() * rowH + 2 * pad, withAlpha(0x00000060, boxAlpha));
    float cy = y + pad;
    for (const Piece& p : pieces) {
        const Row& r = rows[p.row];
        if (p.first && !r.name.empty())
            o.text(left, cy, r.name, withAlpha(r.nameColor, r.alpha), s, true, FontStyle::Bold);
        o.text(p.x, cy, p.text, withAlpha(r.textColor, r.alpha), s);
        cy += rowH;
    }
}
