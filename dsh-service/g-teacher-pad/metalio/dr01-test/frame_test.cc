#include "g_teacher_dr01.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace g_teacher_dr01;
void write32(std::vector<uint8_t>& f, size_t at, uint32_t x) {
    for (int shift = 24; shift >= 0; shift -= 8) f[at++] = x >> shift;
}
std::string model(std::string text = "AI reply") {
    return R"({"status":"completed","output":[{"type":"reasoning"},{"type":"message","role":"assistant","content":[{"type":"output_text","text":")" + text + R"("}]}]})";
}
std::vector<uint8_t> frame(std::string m, std::string t, std::string k, size_t p) {
    std::vector<uint8_t> f(20);
    std::copy_n("DR01", 4, f.begin());
    write32(f, 4, m.size()); write32(f, 8, t.size()); write32(f, 12, k.size()); write32(f, 16, p);
    f.insert(f.end(), m.begin(), m.end()); f.insert(f.end(), t.begin(), t.end());
    f.insert(f.end(), k.begin(), k.end()); f.insert(f.end(), p, 0xfa);
    return f;
}
int main() {
    FrameView out;
    auto verify = [&](const std::vector<uint8_t>& v, Error e) {
        assert(ParseFirstFrame(v.data(), v.size(), out) == e);
        if (e != Error::kOk) assert(!out.audio && !out.transcript && !out.audio_size && !out.transcript_size && !out.reply[0]);
    };
    auto good = frame(model(R"(从前有一只小鸭子。\n第二行\ud83d\ude42)"), "下一步🙂", "", 10);
    verify(good, Error::kOk);
    assert(out.audio_size == 10 && out.audio[0] == 0xfa && std::string(out.transcript, out.transcript_size) == "下一步🙂");
    assert(std::string(out.reply) == "从前有一只小鸭子。\n第二行🙂");
    verify(frame("{}", "下一步", "", 2), Error::kInvalidResponse);
    verify(frame(model(std::string(2048, 'a')), "x", "", 2), Error::kOk);
    assert(std::string(out.reply).size() == 2048);
    verify(frame(model(std::string(2049, 'a')), "x", "", 2), Error::kInvalidResponse);
    verify(frame(model(R"(x\u0000y)"), "x", "", 2), Error::kInvalidResponse);
    verify(frame(model(R"(x\u202ey)"), "x", "", 2), Error::kInvalidResponse);
    verify(frame(model(" "), "x", "", 2), Error::kInvalidResponse);
    verify(frame(R"({"status":"completed","output":[{"type":"message","role":"user","content":[{"type":"output_text","text":"not a reply"}]}]})", "x", "", 2), Error::kInvalidResponse);
    verify(frame(R"({"status":"completed","output":[{"type":"message","role":"assistant","content":[{"type":"output_text","text":"first "},{"type":"output_text","text":"second"}]}]})", "x", "", 2), Error::kOk);
    assert(std::string(out.reply) == "first second");
    for (size_t n = 0; n < good.size(); ++n) {
        assert(ParseFirstFrame(good.data(), n, out) == Error::kInvalidResponse);
        assert(!out.audio && !out.transcript);
    }
    auto trailing = good;
    trailing.push_back(0);
    verify(trailing, Error::kInvalidResponse);
    for (size_t o : {size_t{4}, size_t{8}, size_t{12}, size_t{16}}) {
        auto huge = good;
        write32(huge, o, 0xffffffff);
        verify(huge, Error::kInvalidResponse);
    }
    verify(frame("{}", "x", "", 1), Error::kInvalidResponse);
    verify(frame("{}", "x", "", 0), Error::kInvalidResponse);
    verify(frame("{}", "x", "", 576002), Error::kInvalidResponse);
    verify(frame(model() + std::string(16384 - model().size(), ' '), std::string(512,'x'), "", 576000), Error::kOk);
    verify(frame("[]", "x", "", 2), Error::kInvalidResponse);
    verify(frame("{}", "", "", 2), Error::kInvalidResponse);
    verify(frame("{}", std::string(513,'x'), "", 2), Error::kInvalidResponse);
    verify(frame("{}", "a\u202e", "", 2), Error::kInvalidResponse);
    verify(frame("{}", "\xed\xa0\x80", "", 2), Error::kInvalidResponse);
    verify(frame("{}", "\xf0\x80\x80\x80", "", 2), Error::kInvalidResponse);
    verify(frame("{}", "\xf4\x90\x80\x80", "", 2), Error::kInvalidResponse);
    verify(frame("{}", std::string(1,'\0'), "", 2), Error::kInvalidResponse);
    verify(frame("{}", "x", std::string(64, 'a'), 0), Error::kNeedsContinuation);
    verify(frame("{}", "x", std::string(64, 'a'), 2), Error::kInvalidResponse);
    verify(frame("{}", "x", std::string(64, 'A'), 0), Error::kInvalidResponse);
    verify(frame("{}", "x", std::string(63, 'a'), 0), Error::kInvalidResponse);
    std::mt19937 rng(321);
    for (int i = 0; i < 200000; ++i) {
        auto fuzz = good;
        for (unsigned j = rng()%10; j > 0; --j) fuzz[rng() % fuzz.size()] = rng();
        const auto e = ParseFirstFrame(fuzz.data(), rng() % (fuzz.size()+1), out);
        if (e != Error::kOk) assert(!out.audio && !out.transcript);
    }
    std::puts("DR01 parser: limits, UTF-8, all truncation offsets, continuation, trailing data and 200,000 mutations passed");
}
