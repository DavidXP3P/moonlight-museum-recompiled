// Story scripts, triggers and font (bank 2).  docs/file_formats.md §3, §7.
#pragma once

#include "common.hpp"

namespace mmr::fmt {

constexpr std::uint32_t kScriptPointers = 0x4BB84;  // 14 near pointers into segment 2 [code 4000:BBD4]
constexpr int kScriptCount = 14;
constexpr std::uint32_t kUnusedScript = 0x2C508;    // complete 15th script, unreferenced [data+code]
constexpr std::uint32_t kTriggerTable = 0x2EDDF;    // 15 TriggerEntry [code state 9, 4000:1AE4]
constexpr int kTriggerCount = 15;
constexpr std::uint32_t kFont = 0x2D9DF;            // 0xB0 text glyphs, then labels/digits/Latin (0x140 tiles)
constexpr int kFontGlyphs = 0xB0;

/// State 9 looks up the requested room ID [runtime: every row reached].
struct TriggerEntry {
    le16 room_id;      // stage ID word, or 0x0000 (new game) / 0xFFFF (epilogue)
    le16 script;       // index into the 14 pointers
    le16 next_state;   // GameState after the script
};
static_assert(sizeof(TriggerEntry) == 6);

/// Script opcodes (bytes >= 0xF0); command table 4000:BD6C.
enum class ScriptOp : std::uint8_t {
    NewLine = 0xF0,     // also 0xF7-0xFD
    Wait = 0xF1,        // + n frames (B skips)
    WaitButton = 0xF2,
    Portrait = 0xF3,    // + speaker label n (tile codes at 4000:BBA0)
    Panel = 0xF4,       // + n, see panel_target(): 0 / 1-27 / 28+ select different sources
    Effect = 0xF5,      // + screen effect n
    Sound = 0xF6,       // + sound n, 0 stops
    Clear = 0xFE,
    End = 0xFF,         // sets bit 2 of 0x1399
};
/// What `F4 n` shows [code 4000:BCD4 -> F148]:
///   n == 0        raw screen 0x7101 (FACB, AX = 0x00EC)
///   1 <= n <= 27  BPE panel from directory word F000:[2n], i.e. stream index n-1
///   n > 27        raw screen 0x70ED + n (FACB, AX = 0x01EC): 28-30 -> 0x7109-0x710B
struct PanelTarget { bool raw_screen; unsigned id; };
constexpr PanelTarget panel_target(std::uint8_t n) {
    if (n == 0) return {true, 0x7101};
    if (n <= 27) return {false, unsigned(n - 1)};
    return {true, 0x70EDu + n};
}

constexpr int script_op_args(std::uint8_t op) {
    return (op == 0xF1 || (op >= 0xF3 && op <= 0xF6)) ? 1 : 0;
}

/// Character codes 0x00-0xAF -> UTF-8 [data: transcribed from glyphs, all 14
/// scripts decode to coherent Japanese].  0xAE/0xAF are blank glyphs.
inline constexpr const char* kCharset[kFontGlyphs] = {
    "あ","い","う","え","お","か","き","く","け","こ","さ","し","す","せ","そ","た",
    "ち","つ","て","と","な","に","ぬ","ね","の","は","ひ","ふ","へ","ほ","ま","み",
    "む","め","も","や","ゆ","よ","ら","り","る","れ","ろ","わ","を","ん","が","ぎ",
    "ぐ","げ","ご","ざ","じ","ず","ぜ","ぞ","だ","ぢ","づ","で","ど","ば","び","ぶ",
    "べ","ぼ","ぱ","ぴ","ぷ","ぺ","ぽ","ぁ","ぃ","ぅ","ぇ","ぉ","っ","ゃ","ゅ","ょ",
    "ア","イ","ウ","エ","オ","カ","キ","ク","ケ","コ","サ","シ","ス","セ","ソ","タ",
    "チ","ツ","テ","ト","ナ","ニ","ヌ","ネ","ノ","ハ","ヒ","フ","ヘ","ホ","マ","ミ",
    "ム","メ","モ","ヤ","ユ","ヨ","ラ","リ","ル","レ","ロ","ワ","ヲ","ン","ガ","ギ",
    "グ","ゲ","ゴ","ザ","ジ","ズ","ゼ","ゾ","ダ","ヂ","ヅ","デ","ド","バ","ビ","ブ",
    "ベ","ボ","パ","ピ","プ","ペ","ポ","ァ","ィ","ゥ","ェ","ォ","ッ","ャ","ュ","ョ",
    "「","」","、","。","…","！","？","：","月","ー","人","『","』","夜","　","　",
};

}  // namespace mmr::fmt
