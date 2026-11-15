// Chat im Spiel (online): Enter öffnet das Eingabefeld, Enter schickt, Esc bricht ab. Alle auf dem Server sehen jede
// Zeile; "/ki TEXT" geht zusätzlich an die KI des Hosts (Claude Code mit dem MCP-Server aus tools/mcp), die im Chat
// antwortet – solange sie an einem Wunsch arbeitet, zeigt der Chat "KI überlegt ...".
//
// Netz: eigene Zeilen gehen mit fortlaufender Nummer an den Server und werden wiederholt, bis er sie bestätigt
// (ChatMsg::ackSeq); der Server schickt die neuesten Zeilen an alle (siehe server/ServerChat.cpp).

#include <algorithm>
#include <cmath>
#include <format>

#include "core/Log.h"
#include "game/Game.h"
#include "platform/Keys.h"

namespace {
uint32_t withAlpha(uint32_t rgba, float alpha) { // Deckkraft einer Farbe (sRGB 0xRRGGBBAA) mit alpha 0..1 malnehmen
    return (rgba & 0xFFFFFF00u) | (uint32_t)std::clamp(alpha * (float)(rgba & 0xFF), 0.0f, 255.0f);
}
constexpr float kChatResendSeconds = 0.3f; // unbestätigte Zeile so oft erneut schicken
constexpr float kChatShowSeconds = 14.0f;  // so lange bleibt eine Zeile bei geschlossenem Chat sichtbar
constexpr size_t kChatKeep = 40;           // Zeilen im Verlauf
constexpr int    kChatShown = 8;           // Zeilen auf dem Bildschirm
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

// Liefert true, wenn der Chat in diesem Frame Esc verbraucht hat (dann nicht das Pausemenü öffnen)
bool Game::updateChat() {
    const Input& input = window_.input();
    if (!options_.chat.empty() && mode_ == Mode::Online && net_.status() == NetClient::Status::Connected && time_ > 2.0f) {
        chatPending_.push_back({++chatSeq_, options_.chat}); // --chat (Tests)
        net_.sendChat(ChatSendMsg{chatSeq_, options_.chat});
        chatSentAt_ = time_;
        options_.chat.clear();
    }
    // Unbestätigte Zeilen erneut schicken (Pakete können verloren gehen)
    if (mode_ == Mode::Online && !chatPending_.empty() && time_ - chatSentAt_ > kChatResendSeconds) {
        for (const auto& [seq, text] : chatPending_) net_.sendChat(ChatSendMsg{seq, text});
        chatSentAt_ = time_;
    }

    if (!chatOpen_) {
        if (input.isMouseCaptured() && !character_.isOpen() && input.wasKeyPressed(VK_RETURN)) openChat();
        return false;
    }
    if (!input.isMouseCaptured() || character_.isOpen()) { // Menü auf: Eingabe verwerfen
        closeChat();
        return false;
    }
    window_.requestTextInput(); // Linux: Texteingabe nur, solange ein Feld offen ist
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
        } else { // lokales Spiel ohne Server: nur hier zu sehen, eine KI gibt es nur auf einem Server
            addChatLocal(ChatLine::Kind::Player, playerName(ownId()), text);
            if (text.starts_with("/ki"))
                addChatLocal(ChatLine::Kind::System, "",
                             "Die KI gibt es nur auf einem Server (Spiel hosten bzw. best3dgame_server).");
        }
    }
    return false;
}

void Game::onChat(const ChatMsg& msg) {
    std::erase_if(chatPending_, [&](const auto& p) { return p.first <= msg.ackSeq; });
    kiThinking_ = msg.kiThinking;
    for (const ChatLine& l : msg.lines) {
        if (l.id <= lastChatId_) continue; // schon gezeigt (der Server wiederholt die neuesten Zeilen)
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
    kiThinking_ = false;
}

// Unten links über den Meldungen: die letzten Zeilen (bei geschlossenem Chat blenden sie nach einer Weile aus), offen
// darunter das Eingabefeld. Die KI schreibt golden, Hinweise des Servers gedämpft
void Game::drawChat(float s, float bottom) {
    Overlay& o = overlay_;
    const float W = (float)window_.clientWidth();
    const float lh = Overlay::lineHeight(s), pad = 6 * s;
    const float width = std::min(W * 0.42f, 520 * s);
    float y = bottom;

    if (chatOpen_) {
        const float h = lh + 2 * pad;
        y -= h;
        o.rect(8 * s, y, width, h, 0x14100CE0);
        o.outline(8 * s, y, width, h, std::max(1.0f, std::round(s)), UiColor::kAccent);
        // Text rechtsbündig abschneiden, wenn er zu lang ist; blinkender Strich als Schreibmarke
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
            o.text(8 * s + pad + 6 * s, y + pad, "Nachricht an alle  ·  /ki TEXT an die KI", UiColor::kTextDim, s, false);
        y -= 4 * s;
    }

    // Zeilen (neueste unten), dazu "KI überlegt ..." als letzte Zeile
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
        case ChatLine::Kind::Ki: rows.push_back({"KI:", e.text, UiColor::kAccent, 0xF2E2A8FF, alpha}); break;
        case ChatLine::Kind::System: rows.push_back({"", e.text, UiColor::kTextDim, UiColor::kTextDim, alpha}); break;
        default: rows.push_back({e.from + ":", e.text, UiColor::kOk, UiColor::kText, alpha}); break;
        }
    }
    if (kiThinking_) {
        const int dots = 1 + (int)std::fmod(time_ * 2.5f, 3.0f);
        rows.push_back({"KI", std::string("überlegt") + std::string((size_t)dots, '.'), UiColor::kAccent,
                        UiColor::kTextDim, 1.0f});
    }
    if (rows.empty()) return;

    // Lange Zeilen umbrechen (an Leerzeichen, notfalls mitten im Wort); Folgezeilen rücken unter den Text ein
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
            // So viele Bytes, wie in die Zeile passen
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
    // Höchstens so viele Bildschirmzeilen wie früher Chatzeilen; die ältesten fallen oben weg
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
