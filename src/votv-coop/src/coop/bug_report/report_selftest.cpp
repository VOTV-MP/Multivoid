// coop/bug_report/report_selftest.cpp -- the un-gated boot selftest of the bug report's pure
// core, run once per session start on both peers (shape: coop/commands/commands_selftest.cpp). A
// redactor that misses a shape leaves a stranger's address in a file a player sends, and nothing
// else would notice. It covers every pure function the report rests on: the redactor, the form
// check, the log-format test, the ini's report form, the printed form of a config value, and the
// endpoint and master-label functions.
//
// Red arm: with the dev row selftest_break_bug_report the first case expects the wrong text, so
// the run must fail. The fixtures are fabricated: 203.0.113.0/24, 198.51.100.0/24 and 2001:db8::/32
// are documentation ranges, and "Pat Example" is no one.

#include "coop/bug_report/report_core.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/config_report.h"
#include "coop/net/endpoint_log.h"
#include "coop/net/master_slots.h"
#include "coop/net/protocol.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <string>
#include <vector>

namespace coop::bug_report {
namespace {

namespace EL = coop::net::endpoint_log;
namespace CR = coop::config_registry;

struct Checker {
    int total = 0, pass = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("bug_report selftest FAIL: %s", what);
    }
};

std::string A(std::string_view v) { return ue_wrap::log::Addr(v); }

std::string Rep(const char* s, int times) {
    std::string out;
    for (int i = 0; i < times; ++i) out += s;
    return out;
}

RedactContext Fixture() {
    RedactContext c;
    c.localAppDataForms = {"C:\\Users\\Pat Example\\AppData\\Local"};
    c.profileForms = {"C:\\Users\\Pat Example"};
    c.selfPlayerId = "11111111222222223333333344444444";
    c.selfKey = "gen:" + std::string(64, 'b');
    return c;
}

std::string Run(const RedactContext& ctx, const std::string& in) {
    Redactor r(ctx);
    return r.Apply(in);
}

// The case a fresh Redactor answers.
void Case(Checker& check, const char* what, const std::string& in, const std::string& want,
          const RedactContext& ctx) {
    check(Run(ctx, in) == want, what);
}

void FolderCases(Checker& check, bool breakIt) {
    const RedactContext fx = Fixture();
    std::string firstWant = "backup -> '%LOCALAPPDATA%\\VotV\\Saved\\x' (39 file(s))";
    if (breakIt) firstWant += " (the wrong text)";
    Case(check, "local app data, backslashes",
         "backup -> 'C:\\Users\\Pat Example\\AppData\\Local\\VotV\\Saved\\x' (39 file(s))", firstWant, fx);
    Case(check, "local app data, slashes", "C:/Users/Pat Example/AppData/Local/VotV/",
         "%LOCALAPPDATA%/VotV/", fx);
    Case(check, "profile", "UE4SS host: 'C:\\Users\\Pat Example\\Downloads\\a09n\\ue4ss.dll'",
         "UE4SS host: '%USERPROFILE%\\Downloads\\a09n\\ue4ss.dll'", fx);
    Case(check, "profile, other case", "c:\\users\\pat example\\x", "%USERPROFILE%\\x", fx);
    Case(check, "a longer name is not the folder, but it is a user's", "C:\\Users\\Pat Examples\\x",
         "C:\\Users\\user#1\\x", fx);
    Case(check, "profile before a paren", "(C:\\Users\\Pat Example)", "(%USERPROFILE%)", fx);
    Case(check, "profile before a comma", "C:\\Users\\Pat Example, x", "%USERPROFILE%, x", fx);
    Case(check, "profile before a sentence's end", "at C:\\Users\\Pat Example.", "at %USERPROFILE%.", fx);
    Case(check, "a dot that continues the name", "C:\\Users\\Pat Example.old\\x",
         "C:\\Users\\user#1\\x", fx);
    Case(check, "profile before CR", "C:\\Users\\Pat Example\r", "%USERPROFILE%\r", fx);
    Case(check, "LocalLow falls to the profile form",
         "C:\\Users\\Pat Example\\AppData\\LocalLow\\x", "%USERPROFILE%\\AppData\\LocalLow\\x", fx);

    RedactContext forms = fx;
    forms.profileForms = {"C:\\\\Users\\\\Pat Example", "C:\\Users\\PATEXA~1"};
    Case(check, "doubled backslashes", "\"C:\\\\Users\\\\Pat Example\\\\x\"", "\"%USERPROFILE%\\\\x\"", forms);
    Case(check, "8.3 short form", "C:\\Users\\PATEXA~1\\Temp", "%USERPROFILE%\\Temp", forms);

    RedactContext chosen = fx;
    chosen.yourForms = {"C:\\Users\\Pat Example\\Documents\\Mine"};
    chosen.downloadedForms = {"D:\\Pat Cache"};
    Case(check, "a folder the player chose, inside the profile", "C:\\Users\\Pat Example\\Documents\\Mine\\x",
         "<your files>\\x", chosen);
    Case(check, "the download folder the player chose", "'D:/Pat Cache/content'", "'<downloaded files>/content'", chosen);
}

void AddressCases(Checker& check) {
    const RedactContext fx = Fixture();
    {
        Redactor r(fx);
        check(r.Apply("ip=" + A("192.168.1.20") + ") -- 3 known") == "ip=addr#1(v4,lan)) -- 3 known",
              "an address mark, then text");
        check(r.Apply("dialed " + A("192.168.1.20") + ":47621 x") == "dialed addr#1(v4,lan):47621 x",
              "the same host keeps its number");
        check(r.Apply(A("192.168.1.20:47621")) == "addr#1(v4,lan)", "the same host with a port");
        check(r.Apply(A("203.0.113.7")) == "addr#2(v4,public)", "a second host is the next number");
        check(r.Counts().addresses == 4, "four marks, four counted");
    }
    struct Row { const char* what; const char* value; const char* want; };
    const Row rows[] = {
        {"v4 loopback", "127.0.0.1", "addr#1(v4,loopback)"},
        {"v6 loopback", "::1", "addr#1(v6,loopback)"},
        {"v6 link-local", "fe80::1", "addr#1(v6,lan)"},
        {"v6 in brackets with a port", "[2001:db8::5]:47621", "addr#1(v6,public)"},
        {"a name with a port", "Home.Example-1.org:10443", "addr#1(name)"},
        {"an empty value", "", "addr#1(empty)"},
        {"a value that is no address", "1.2.3:x:y", "addr#1(unparsed)"},
        {"a list entry", "default,Home=home.example.org:10443", "addr#1(unparsed)"},
        {"a turn endpoint", "turn:203.0.113.9:3478", "addr#1(v4,public)"},
        {"a url", "https://Home.Example.org:10443/x", "addr#1(name)"},
    };
    for (const Row& row : rows) Case(check, row.what, A(row.value), row.want, fx);
    Case(check, "a mark with no close", "x " + A("203.0.113.7").substr(0, 10), "x addr#?(open)", fx);
    {
        Redactor r(fx);
        check(r.Apply("Cert was issued to ip:203.0.113.9:27015, not ip:2001:db8::5") ==
                  "Cert was issued to addr#1(v4,public), not addr#2(v6,public)",
              "GNS's ip: render, a v4 with a port and a bare v6");
    }
    Case(check, "GNS's ip: render, a v6 in brackets", "ip:[2001:db8::5]:27015 x", "addr#1(v6,public) x", fx);
    Case(check, "ip: inside a word is not GNS's render", "skip:1.2.3.4 and zip:1.2.3.4",
         "skip:1.2.3.4 and zip:1.2.3.4", fx);
}

// The join code's backstop: planted in both forms, in the places a code could ever reach a log, and nothing near it harmed.
void CodeCases(Checker& check) {
    const RedactContext fx = Fixture();
    const std::string plain = "KQ7MX2WD", dashed = "KQ7M-X2WD";
    Case(check, "a dashed code, anywhere", "your code is " + dashed + ", keep it", "your code is code#, keep it", fx);
    Case(check, "a dashed code at the line's edges", dashed, "code#", fx);
    Case(check, "a dashed code inside a longer word is not one", "xKQ7M-X2WDx", "xKQ7M-X2WDx", fx);
    Case(check, "a plain code in a JSON body", "{\"code\":\"" + plain + "\",\"x\":1}", "{\"code\":\"code#\",\"x\":1}", fx);
    Case(check, "a plain code tag in a JSON body", "\"codeTag\":\"" + std::string(64, 'a') + "\"", "\"codeTag\":\"code#\"", fx);
    Case(check, "a plain code after code=", "join code=" + plain + " ok", "join code=code# ok", fx);
    Case(check, "a plain code in an escaped JSON body", "\\\"code\\\":\\\"" + plain + "\\\"", "\\\"code\\\":\\\"code#\\\"", fx);
    Case(check, "a plain code with no key is not one", "the id " + plain + " is a word", "the id " + plain + " is a word", fx);
    Case(check, "a status named code is not one", "exit code=404, code: 12", "exit code=404, code: 12", fx);
    Case(check, "a key that only ends in code is not one", "zipcode=" + plain, "zipcode=" + plain, fx);
    Redactor r(fx);
    r.Apply("a " + dashed + " and code=" + plain);
    check(r.Counts().codes == 2, "each code counted once");
}

// A player's own skin file: its name and its id of 64 are one token, and no other run of hex is taken for it.
void SkinCases(Checker& check, const RedactContext& fx) {
    const std::string hex = "0123456789abcdef0123456789abcdef01234567", upper = "0123456789ABCDEF0123456789ABCDEF01234567",
                      id = hex + std::string(24, 'e');
    Case(check, "a skin file's name and its id are one token", "file-" + hex + " FILE-" + upper + " " + id + " x",
         "skin#1 skin#1 skin#1 x", fx);
    Case(check, "two skin files are two tokens", "file-" + hex + ", file-" + std::string(40, 'd'), "skin#1, skin#2", fx);
    Case(check, "a skin file's package", "/Game/Mods/MVSkins/" + id + ".kerfurOmega_KelSkin",
         "/Game/Mods/MVSkins/skin#1.kerfurOmega_KelSkin", fx);
    const std::string kept[] = {"rev " + hex, "file-" + hex.substr(1), "file-" + hex + "0", "profile-" + hex,
                                "id " + std::string(63, 'a'), "id " + std::string(65, 'a'), "id " + std::string(64, 'A')};
    for (const std::string& line : kept) Case(check, "hex that is no skin file's", line, line, fx);
    Redactor r(fx);
    r.Apply("file-" + hex + " " + id);
    check(r.Counts().skins == 2, "each skin name counted");
}

void IdCases(Checker& check) {
    const RedactContext fx = Fixture();
    {
        Redactor r(fx);
        r.Learn("guid 9af578e3c0ffee00112233445566778a");
        check(r.Apply("guid 9af578e3c0ffee00112233445566778a") == "guid player#1", "a 32-hex id");
        check(r.Apply("id 9af578e3..., x") == "id player#1..., x", "a ShortId");
        check(r.Apply("Banned Bob (9af578e3).") == "Banned Bob (player#1).", "a bare 8-hex of a held id");
        check(r.Apply("hash deadbeef.") == "hash deadbeef.", "an 8-hex of no held id stays");
        check(r.Apply("me 11111111.") == "me player#self.", "the reporter's own id counts as held");
    }
    Case(check, "a ShortId is a player id whether or not the bundle holds it", "id deadbeef...",
         "id player#1...", fx);
    Case(check, "an 8-hex of no held id, with one dot, stays", "hash deadbeef.", "hash deadbeef.", fx);
    Case(check, "the reporter's own id", "id 11111111222222223333333344444444", "id player#self", fx);
    Case(check, "a key", "gen:" + std::string(64, 'a') + " and gen:aaaaaaaa...", "key#1 and key#1...", fx);
    Case(check, "the reporter's own key", "gen:" + std::string(64, 'b'), "key#self", fx);
    Case(check, "gen: inside a word is no key", "xgen:" + std::string(31, 'a'), "xgen:" + std::string(31, 'a'), fx);
    SkinCases(check, fx);
    const char* kUntouched[] = {"exe fileversion 4.27.2.0", "nothing to replace here, at all."};
    for (const char* line : kUntouched) Case(check, "a line with nothing to replace", line, line, fx);
    const std::string hex31 = "id " + std::string(31, 'a'), hex33 = "id " + std::string(33, 'a'),
                      hexUpper = "id " + std::string(32, 'A');
    Case(check, "a 31-hex run", hex31, hex31, fx);
    Case(check, "a 33-hex run", hex33, hex33, fx);
    Case(check, "an uppercase 32-hex run", hexUpper, hexUpper, fx);
}

void ConfigCases(Checker& check) {
    const auto row = [](const char* key) { return CR::FindRow(key); };
    check(CR::ValueForLog(row("net.lobby_password"), "hunter2") == "<set>", "a credential row");
    check(CR::ValueForLog(row("net.turn_user"), "bob") == "<set>", "net.turn_user is a credential");
    check(CR::ValueForLog(row("net.master"), "") == "", "net.master, empty");
    check(CR::ValueForLog(row("net.master"), "Public") == "Public", "net.master, a slot label");
    check(CR::ValueForLog(row("net.peer"), "203.0.113.5") == A("203.0.113.5"), "net.peer, an address");
    check(CR::ValueForLog(row("net.peer"), "127.0.0.1") == "127.0.0.1", "net.peer, its default");
    check(CR::ValueForLog(row("browser.lastdirect"), coop::net::kDefaultDirectAddr) ==
              coop::net::kDefaultDirectAddr,
          "browser.lastdirect, its default");
    check(CR::ValueForLog(row("net.master_custom"), "") == "", "net.master_custom, its default");
    check(CR::ValueForLog(row("net.master_custom"), "home.example.org:10443") ==
              A("home.example.org:10443"),
          "net.master_custom, a master of its own");
    check(CR::ValueForLog(nullptr, "x") == "<not shown>", "a null row");
    check(CR::ValueForLog(row("net.nick"), "Bob") == ue_wrap::log::Name("Bob"), "net.nick, a name");
    check(CR::ValueForLog(row("net.nick"), row("net.nick")->defS) == row("net.nick")->defS,
          "net.nick, its default");
    check(CR::ValueForLog(row("net.description"), "a few words") == ue_wrap::log::Text("a few words"),
          "net.description, a text");
    check(CR::ValueForLog(row("net.description"), "") == "", "net.description, its default");
    check(CR::ValueForLog(row("net.lobby_name"), "Bob's game") == ue_wrap::log::Text("Bob's game"),
          "net.lobby_name, a text");
    check(CR::ValueForLog(row("net.server"), "bob") == ue_wrap::log::Text("bob"), "net.server, a text");
    check(CR::ValueForLog(row("voice.mic_device"), "Headset") == ue_wrap::log::Text("Headset") &&
              CR::ValueForLog(row("voice.output_device"), "Speakers") == ue_wrap::log::Text("Speakers"),
          "the audio devices, texts");

    const std::vector<std::string> in = {"[net]", "; peer=203.0.113.5", "net.lobby_password=hunter2",
                                         "net.peer=203.0.113.5", "net.peer=127.0.0.1",
                                         "net.lobby_pasword=hunter2", "=x", "voice.mode=activation", "net.nick=Bob",
                                         "[net] ; free text 203.0.113.5"};
    const std::vector<std::string> want = {"[net]", "net.lobby_password=<set>",
                                           "net.peer=" + A("203.0.113.5"), "net.peer=127.0.0.1",
                                           "net.lobby_pasword=<not shown>", "voice.mode=activation",
                                           "net.nick=" + ue_wrap::log::Name("Bob"),
                                           "[net]"};
    check(coop::config::IniLinesForReport(in) == want, "the ini's report form");
}

void EndpointCases(Checker& check) {
    check(EL::IsOfficialHost("master.multivoid.dev") && EL::IsOfficialHost("MASTER.multivoid.dev") &&
              EL::IsOfficialHost("multivoid.dev"),
          "the project's own hosts");
    check(!EL::IsOfficialHost("evilmultivoid.dev") && !EL::IsOfficialHost("multivoid.dev.example.com") &&
              !EL::IsOfficialHost("203.0.113.9") && !EL::IsOfficialHost("stun.l.google.com"),
          "hosts that are not the project's");
    check(EL::LogEndpoint("https://master.multivoid.dev:10443/x") == "https://master.multivoid.dev:10443/x",
          "an official endpoint prints plain");
    check(EL::LogEndpoint("home.example.org:10443") == A("home.example.org:10443"),
          "another endpoint is marked");
    check(EL::LogEndpointList("master.multivoid.dev:3478,turn:203.0.113.9:3478") ==
              "master.multivoid.dev:3478," + A("turn:203.0.113.9:3478"),
          "an endpoint list");
    check(EL::JoinHostPort("::1", "5") == "[::1]:5" && EL::JoinHostPort("[::1]", "5") == "[::1]:5" &&
              EL::JoinHostPort("h", "5") == "h:5",
          "host and port joined");
    check(EL::HostPart("[::1]:5555") == "::1", "the host part of a bracketed v6");

    namespace MS = coop::net::master_slots;
    const std::vector<MS::Slot> slots = MS::Compose("203.0.113.9:10443", nullptr);
    check(slots.size() == 2 && slots[0].label == "Public" && slots[1].label == "Custom" &&
              slots[0].url == coop::net::kOfficialMaster && slots[1].url == "203.0.113.9:10443",
          "the two slots: Public, then Custom at its address");
}

bool Says(const char* got, const char* want) { return got && std::strcmp(got, want) == 0; }

void FormCases(Checker& check) {
    const char* const kShort = "Please describe what happened (at least 20 characters).";
    Form f;
    f.happened = Rep("\xD0\xB0", 19);  // U+0430, 19 code points in 38 bytes
    check(Says(ValidateForm(f), kShort), "19 code points is too short");
    f.happened = Rep("\xD0\xB0", 20);
    check(ValidateForm(f) == nullptr, "20 code points is enough");
    f.happened = "  " + std::string(18, 'x') + "  ";
    check(Says(ValidateForm(f), kShort), "the form is trimmed before it is counted");
    f.happened = std::string(20, 'x');
    f.contact = std::string(129, 'c');
    check(Says(ValidateForm(f), "That text is too long."), "a 129-byte contact");
    f.contact = std::string(128, 'c');
    check(ValidateForm(f) == nullptr, "a 128-byte contact");
    f.expected = std::string(4001, 'e');
    check(Says(ValidateForm(f), "That text is too long."), "an expectation over its cap");

    Form g;
    g.happened = "a";
    g.expected = "b";
    g.contact = "c";
    check(ReportText(g, "no world") == "What happened:\na\n\nWhat you expected:\nb\n\nContact: c\nPosition: no world\n",
          "the report's text");

    check(IsReadableLogFormat("log format 3") && IsReadableLogFormat("log format 3\r"),
          "this build's log format");
    check(!IsReadableLogFormat("log format 2") && !IsReadableLogFormat("log format 4") &&
              !IsReadableLogFormat("[12:00:00] [INFO ] x"),
          "another log format, an older one left out");
}

// The name and text marks as the redactor reads them, and the paths of other people's accounts.
void NameCases(Checker& check) {
    namespace L = ue_wrap::log;
    RedactContext fx = Fixture();
    fx.selfNames = {"Pat Example", "\xD0\x9F\xD0\xB0\xD1\x82"};
    {
        Redactor r(fx);
        check(r.Apply("asked '" + L::Name("Ann") + "' -> '" + L::Name("Ann2") + "'") == "asked 'name#1' -> 'name#2'",
              "names count in the order they first appear");
        check(r.Apply(L::Name("Ann") + " left") == "name#1 left", "equal names share a number");
        check(r.Apply(L::Name("Pat Example")) == "name#self", "the reporter's own name");
        check(r.Apply(L::Name(std::wstring(L"\x041F\x0430\x0442"))) == "name#self", "the own name, wide and Cyrillic");
        check(r.Apply(L::Name(std::wstring(L"\x0411\x043E\x0431"))) == "name#3", "another wide Cyrillic name");
        check(r.Apply(L::Text("Ann") + " " + L::Text("a b") + " " + L::Text("Ann")) == "text#1 text#2 text#1",
              "texts count apart from names");
        check(r.Apply(L::Name(std::string("a") + L::kAddrClose + "b")) == "name#4", "a nested bracket stays inside its mark");
        check(r.Apply(L::Name(std::string_view("a\0b\r\nc", 6))) == "name#5", "NUL, CR and LF stay inside the mark");
        check(r.Counts().names == 8 && r.Counts().texts == 3, "names and texts counted by replacement");
    }
    Case(check, "a name mark with no close", "x " + L::Name("Ann").substr(0, 10), "x name#?(open)", fx);
    Case(check, "a text mark with no close", "x " + L::Text("Ann").substr(0, 10) + " y", "x text#?(open)", fx);

    RedactContext off = fx;
    off.nameTextPathRulesOff = true;
    Case(check, "the control run keeps names, texts and every path",
         "n " + L::Name("Ann") + " t " + L::Text("a b") + " C:\\Users\\Pat Example\\x C:\\Users\\Bob\\y " + A("203.0.113.7"),
         "n Ann t a b C:\\Users\\Pat Example\\x C:\\Users\\Bob\\y addr#1(v4,public)", off);

    Redactor users(fx);
    const auto user = [&](const std::string& in) { return users.Apply(in); };
    check(user("C:\\Users\\Bob\\Desktop") == "C:\\Users\\user#1\\Desktop", "another account's folder");
    check(user("C:/Users/bob/x") == "C:/Users/user#1/x", "slashes and the name's case");
    check(user("\"C:\\\\USERS\\\\Bob\\\\x\"") == "\"C:\\\\USERS\\\\user#1\\\\x\"", "doubled backslashes and the word's case");
    check(user("\\\\?\\C:\\Users\\Ann\\x") == "\\\\?\\C:\\Users\\user#2\\x", "a long path, the next number");
    check(user("C:\\Users\\Public\\x C:\\Users\\Default\\x C:\\Users\\Default User\\x C:\\Users\\All Users\\x") ==
              "C:\\Users\\Public\\x C:\\Users\\Default\\x C:\\Users\\Default User\\x C:\\Users\\All Users\\x",
          "the folders every machine has");
    check(user("at C:\\Users\\O'Neil\\x") == "at C:\\Users\\user#3\\x", "a quote in the name");
    check(user("copy 'C:\\Users\\Bob' ok") == "copy 'C:\\Users\\user#1' ok", "the quote that opened the path ends it");
    check(user("copy 'C:\\Users\\O'Neil\\x' ok") == "copy 'C:\\Users\\user#3\\x' ok", "a quote in the name of a quoted path");
    check(user("copy 'C:\\Users\\O'Neil' ok") == "copy 'C:\\Users\\user#3' ok", "a quote in the name that ends a quoted path");
    check(user("open 'C:\\Users\\Bob' failed for " + L::Name("Alice") + " see D:\\x").find("Alice") == std::string::npos,
          "a mark after a quoted path keeps its rule");
    check(user("C:\\Users\\Bob, " + L::Name("Alice") + " D:\\x").find("Alice") == std::string::npos, "and after a comma");
    check(user("from 'C:\\Users\\Bob' to 'D:\\y'") == "from 'C:\\Users\\user#1' to 'D:\\y'", "a second quoted path");
    check(user("C:\\Users\\Bob:x C:\\Users\\Bob*y C:\\Users\\Bob?z") == "C:\\Users\\user#1:x C:\\Users\\user#1*y C:\\Users\\user#1?z",
          "a byte Windows forbids ends the name");
    check(user("D:\\Users\\Bob\\x") == "D:\\Users\\user#1\\x", "any drive");
    check(user("C:\\Users\\Pat Example\\x") == "%USERPROFILE%\\x", "the reporter's own folder is still its token");
    check(user("C:\\MyUsers\\Bob\\x") == "C:\\MyUsers\\Bob\\x", "a folder that only ends in Users");
    check(user("'C:\\Users\\Bob' next D:\\Users\\Ann\\x") == "'C:\\Users\\user#1' next D:\\Users\\user#2\\x", "a bare path after a quoted one");
    check(users.Counts().users == 17, "users counted by replacement");

    Redactor ends(fx);
    const auto end = [&](const std::string& in) { return ends.Apply(in); };
    check(end("C:\\\\\\\\Users\\\\\\\\Dan\\\\\\\\x") == "C:\\\\\\\\Users\\\\\\\\user#1\\\\\\\\x",
          "a path escaped twice has four slashes at each separator");
    check(end("(C:\\Users\\Eve) failed") == "(C:\\Users\\user#2) failed", "a paren and a space end the name");
    check(end("[C:\\Users\\Eve] x") == "[C:\\Users\\user#2] x" && end("C:\\Users\\Eve; done") == "C:\\Users\\user#2; done",
          "a bracket and a semicolon end it, and one person keeps one number");
    check(end("C:\\Users\\Smith, John\\x ok") == "C:\\Users\\user#3\\x ok", "a comma with a separator after it stays in the name");
    check(end("C:\\Users\\Dan, then") == "C:\\Users\\user#1, then", "a comma with none after it ends the name");

    RedactContext game = fx;
    game.gameForms = {"D:\\Games\\Pat's VotV", "C:\\Users\\Pat Example\\Games\\VotV"};
    Case(check, "the game's folder", "D:\\Games\\Pat's VotV\\VotV\\Binaries\\x", "%GAME%\\VotV\\Binaries\\x", game);
    Case(check, "the game's folder inside the profile, the longer form", "C:\\Users\\Pat Example\\Games\\VotV\\x",
         "%GAME%\\x", game);
}

// The name and text marks beside the address mark, and the strip the console reads them through.
void MarkCases(Checker& check) {
    namespace L = ue_wrap::log;
    const std::string close = L::kAddrClose;
    const std::string nameOpen = L::kNameOpen, textOpen = L::kTextOpen;
    check(L::Name("Pat") == nameOpen + "Pat" + close, "a name mark");
    check(L::Text("a lobby") == textOpen + "a lobby" + close, "a text mark");
    check(L::Name(std::string("a") + close + "b") == nameOpen + "a?b" + close, "a bracket in a value");
    check(L::Name(std::string_view("a\0b\r\n\tc", 7)) == nameOpen + "a?b???c" + close,
          "NUL, CR, LF and a tab in a value");
    check(L::Addr(std::string_view("1\0", 2)) == std::string(L::kAddrOpen) + "1?" + close,
          "an address mark replaces the same bytes");
    check(L::Name(std::wstring(L"\x041F\x0430")) == nameOpen + "\xD0\x9F" "\xD0\xB0" + close,
          "a wide Cyrillic name is UTF-8");
    check(L::Text(std::wstring(L"a\xD800" L"b")) == textOpen + "a?b" + close, "a lone surrogate");
    check(L::Name(std::wstring(L"\xD83D\xDE00")) == nameOpen + "\xF0\x9F\x98\x80" + close,
          "a surrogate pair is one character");

    char buf[64];
    const std::string line = "x '" + L::Name("Pat") + "' " + L::Addr("1.2.3.4") + " " + L::Text("t u");
    check(L::StripMarks(line, buf, sizeof(buf)) == 19 && std::strcmp(buf, "x 'Pat' 1.2.3.4 t u") == 0,
          "the strip keeps the values");
    check(L::StripMarks(nameOpen + "open", buf, sizeof(buf)) == 4 && std::strcmp(buf, "open") == 0,
          "the strip of an unclosed mark");
    check(L::StripMarks("abcdef", buf, 4) == 3 && std::strcmp(buf, "abc") == 0, "the strip stops at its buffer");
}

// A 1500-byte line, which the logger writes whole: the smoke looks for its last word.
void LongLine() {
    static const char kEnd[] = "END-OF-LONG-LINE";
    std::string line = "bug_report selftest: one long line, written whole: ";
    while (line.size() + sizeof(kEnd) - 1 < 1500) line += "0123456789";
    line.resize(1500 - (sizeof(kEnd) - 1));
    line += kEnd;
    UE_LOGI("%s", line.c_str());
}

}  // namespace

bool RunSelftest() {
    Checker check;
    const bool breakIt = coop::config::ResolveFlag(coop::config_registry::rows::selftest_break_bug_report);
    FolderCases(check, breakIt);
    AddressCases(check);
    IdCases(check);
    CodeCases(check);
    ConfigCases(check);
    EndpointCases(check);
    FormCases(check);
    NameCases(check);
    MarkCases(check);
    LongLine();

    if (check.pass == check.total) {
        UE_LOGI("bug_report selftest: ALL PASS (%d checks)", check.total);
        return true;
    }
    UE_LOGE("bug_report selftest: %d/%d checks passed", check.pass, check.total);
    return false;
}

}  // namespace coop::bug_report
