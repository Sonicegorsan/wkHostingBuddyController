#include "SchemeImport.h"
#include "SchemePath.h"
#include "SchemeSave.h"
#include "SchemeIdentity.h"
#include "SchemeFixtures.h"
#include <cstdio>
using namespace SchemeImport;

int main()
{
    int failures = 0;
    auto check = [&](bool b, const char* s) {
        if (!b)
        {
            ++failures;
            std::printf("FAIL %s\n", s);
        }
    };
    {
        Bytes lobby{};
        // Received lobby values from the post-round Full Wormage reproduction.
        constexpr unsigned delays[]{162, 166, 170, 174, 178, 182, 186};
        for (auto offset : delays)
            lobby[offset + 1] = 2;
        lobby[189] = lobby[191] = 2;
        auto match = lobby;
        for (auto offset : delays)
        {
            match[offset] = 1;
            match[offset + 1] = 1;
        }
        match[189] = 3;
        match[191] = 1;
        RoundBaseline baseline;
        baseline.entering(lobby);
        baseline.entering(match);
        Bytes sent{};
        memcpy(sent.data(), baseline.confirmed(match.data()), sent.size());
        auto received = lobby;
        received[3] = 1; // !showtime on is the first changed import field.
        const CommandQueue::Request showtime{"showtime", "!showtime on", base + 3, 1};
        check(sent != match && !changedOutside(sent, received.data(), showtime),
            "match preparation cannot make the first server reply look like an external scheme change");
        received[22] = 45;
        check(changedOutside(sent, received.data(), showtime),
            "genuine unrelated turn-time changes remain detectable");
        received = lobby;
        received[303] = 1;
        const CommandQueue::Request wide{"extended", "", base + 300, 0, 4};
        check(!changedOutside(sent, received.data(), wide),
            "ignore all four bytes of a pending field");
        received[304] = 1;
        check(changedOutside(sent, received.data(), wide),
            "check the first byte past a pending field");
        baseline.reset();
        check(baseline.confirmed(received.data()) == received.data(),
            "server updates or disconnects discard the retained round baseline");
    }
    check(SchemePath::relative("Beginner.wsc").has_value() &&
              SchemePath::relative("Folder/Beginner.WSC") == "Folder\\Beginner.WSC",
        "native source-root file/subdirectory choices");
    check(!SchemePath::relative("../outside.wsc") && !SchemePath::relative("C:\\outside.wsc") &&
              !SchemePath::relative("\\\\server\\file.wsc") &&
              !SchemePath::relative("folder\\..\\file.wsc") && !SchemePath::relative("<folder>") &&
              !SchemePath::relative("a.wsc "),
        "reject paths escaping the native source root and directory placeholders");
    std::vector<uint8_t> v1(221, 0);
    memcpy(v1.data(), "SCHM", 4);
    v1[4] = 1;
    auto p = parse(v1);
    check(p && read(p.bytes, 297, 2) == 100 && read(p.bytes, 300, 4) == 0x3d70,
        "legacy scheme pads exact native extended defaults");
    auto bad = v1;
    bad.pop_back();
    check(!parse(bad), "reject truncated v1");
    bad = v1;
    bad.push_back(0);
    check(!parse(bad), "reject trailing v1");
    bad = v1;
    bad[0] = 'X';
    check(!parse(bad), "reject magic");
    bad = v1;
    bad[4] = 4;
    check(!parse(bad), "reject future header version");
    std::vector<uint8_t> v3(297, 0);
    memcpy(v3.data(), "SCHM", 4);
    v3[4] = 3;
    p = parse(v3);
    check(p && p.bytes[401] == 1, "short v3 defaults last field");
    v3.push_back(1);
    check(!parse(v3), "reject future extended version");
    v3[297] = 0;
    v3.resize(408);
    check(!parse(v3), "reject oversized extended block");
    Bytes current{};
    std::copy(extendedDefaults.begin(), extendedDefaults.end(), current.begin() + 292);
    {
        SchemeIdentity::State identity;
        const std::string custom = "[ User defined ]";
        auto changed = current;
        changed[0] = 17;
        check(identity.label(current, custom) == custom && !identity.fileLabel(current) &&
                  identity.replaceOnInput(current),
            "custom caption is replace-on-input display state rather than a save filename");
        identity.set(SchemeIdentity::Origin::Preset, "[ Normal ]", current);
        check(identity.label(current, custom) == "[ Normal ]" &&
                  identity.label(changed, custom) == "[ Normal ] *",
            "confirmed preset changes add the native star");
        check(identity.label(current, custom) == "[ Normal ]",
            "temporary import packets do not permanently mark a completed preset import dirty");
        identity.observe(changed);
        check(identity.label(current, custom) == "[ Normal ] *",
            "after a confirmed edit the native dirty flag remains set even when values are restored");
        identity.set(SchemeIdentity::Origin::File, "CE TEST.wsc", current);
        check(identity.label(current, custom) == "CE TEST" && identity.fileLabel(current) &&
                  !identity.replaceOnInput(current),
            "unchanged file displays its native stem and retains an editable save destination");
        check(identity.label(changed, custom) == custom && !identity.fileLabel(changed),
            "partial import or a received edit becomes custom without an implicit overwrite destination");
        auto hidden = current;
        hidden[401] ^= 1;
        check(identity.label(hidden, custom) == custom,
            "unavailable extended tail differences prevent false file identity");
        identity.set(SchemeIdentity::Origin::File, "Saved copy.wsc", changed);
        check(identity.label(changed, custom) == "Saved copy" && identity.fileLabel(changed),
            "successful save establishes the actual received state as the new file basis");
        identity.set(SchemeIdentity::Origin::Preset, "[ Normal ]", current, true);
        check(identity.label(current, custom) == "[ Normal ] *",
            "reopening an already modified native preset retains its star");
        check(identity.replaceOnInput(current),
            "preset captions and stars are replaced on first naming input");
        identity.set(SchemeIdentity::Origin::File, custom + ".WSC", current);
        check(identity.label(current, custom) == custom && identity.fileLabel(current) &&
                  !identity.replaceOnInput(current),
            "file named like the localized custom caption is distinguished by metadata, not its spelling");
        identity.observe(changed);
        check(identity.label(changed, custom) == custom && !identity.fileLabel(changed) &&
                  identity.replaceOnInput(changed),
            "editing a same-caption file changes placeholder semantics even when visible text is identical");
        check(SchemeIdentity::fileCaption("a.wsc.backup") == "a.wsc.backup",
            "only a terminal recognized WSC extension is hidden");
    }
    {
        auto received = current;
        received[0] = 255;
        received[110] = 254;
        received[401] = 3;
        const auto saved = SchemeSave::encode(received);
        const auto restored = parse(saved);
        check(saved.size() == 407 && restored && restored.bytes == received,
            "saved confirmed snapshot preserves full hidden and extended payload");
        check(SchemeSave::filename("New scheme") == "New scheme.wsc" &&
                  SchemeSave::filename("[SIBASA] Surf Punch.wsc") == "[SIBASA] Surf Punch.wsc",
            "native editable file name and bracketed user scheme survive saving");
        check(SchemeSave::filename("[ User defined ]") == "[ User defined ].wsc" &&
                  SchemeSave::filename("[ Новичок ]") == "[ Новичок ].wsc",
            "explicit bracketed filenames are legal; generated captions are blocked by UI state");
        check(!SchemeSave::filename("{{01}} Beginner.wsc") && !SchemeSave::filename("../escape") &&
                  !SchemeSave::filename("C:\\outside") && !SchemeSave::filename("Foo*"),
            "preset labels and paths outside the selected root cannot be file actions");
    }
    current[21] = 100;
    current[22] = 45;
    current[23] = 15;
    current[24] = 2;
    current[17] = 1;
    auto target = current;
    target[22] = 255;
    target[23] = static_cast<uint8_t>(-116);
    target[0] = 255;
    target[7] = 42;
    auto plan = diff(target, current);
    check(plan.changes.size() == 2 && plan.limitations.size() == 2,
        "exact changes plus explicit unavailable255 and bounty limitations");
    check(
        plan.changes[0].command == "!turntime inf" && plan.changes[1].command == "!roundtime 116s",
        "signed legacy timers use verified units");
    target = current;
    target[0x24] = 255;
    current[0x24] = 10;
    target[0xc1] = 35;
    current[0xc1] = 0;
    plan = diff(target, current);
    check(plan.changes.empty(), "unlimited ammo and legacy fuel default compare semantically");
    target = current;
    target[0x11c] = 0;
    current[0x11c] = 1;
    plan = diff(target, current);
    check(plan.changes.size() == 1 && plan.changes[0].command == "!ammo mail strike 0",
        "mail strike alias is preserved");
    auto refused = plan.changes.front();
    auto partial = withRefusals(plan, {refused});
    check(partial.changes.empty() && partial.limitations.size() == 1 &&
              partial.limitations[0].find("mail strike ammo") != std::string::npos,
        "runtime refusal becomes an explicit named limitation instead of a pending supported change");
    refused.wanted = 1;
    partial = withRefusals(plan, {refused});
    check(partial.changes.size() == 1 && partial.limitations.empty(),
        "refusal for another value cannot conceal new target differences");
    target = current;
    target[217] = 0;
    current[217] = 1;
    target[22] = 30;
    plan = diff(target, current);
    check(plan.changes.size() == 1 && plan.changes[0].command == "!turntime 30" &&
              plan.limitations.size() == 1,
        "Freeze hidden power is a limitation; independent supported diff survives");
    target = current;
    plan = diff(target, current, true);
    check(plan.limitations.empty(),
        "equal unsupported slots do not create fictitious limitations in replacement plan");
    check(std::is_sorted(plan.changes.begin(), plan.changes.end(),
              [](const auto& a, const auto& b) { return a.address < b.address; }),
        "import follows WSC field order, including group flags before weapons");
    const auto firstWeapon = std::find_if(plan.changes.begin(), plan.changes.end(),
        [](const auto& r) { return r.address == base + 36; });
    constexpr const char* firstNames[]{"bazooka ammo", "bazooka power", "bazooka delay",
        "bazooka crate", "homing missile ammo", "homing missile power", "homing missile delay",
        "homing missile crate", "mortar ammo", "mortar power", "mortar delay", "mortar crate"};
    bool weaponOrder = std::distance(firstWeapon, plan.changes.end()) >= 12;
    for (unsigned i = 0; weaponOrder && i < 12; ++i)
        weaponOrder = firstWeapon[i].name == firstNames[i];
    check(weaponOrder,
        "WSC weapon order starts bazooka, homing missile, mortar with four values each");
    target = current;
    target[221] = 1;
    target[291] = 1;
    plan = diff(target, current);
    check(plan.changes.empty() && plan.limitations.size() == 2,
        "native hidden superweapon power and crate fields not sent as named commands");
    target = current;
    target[0xc0] = 10;
    current[0xc0] = 0;
    plan = diff(target, current, true);
    check(std::any_of(plan.changes.begin(), plan.changes.end(),
              [](auto& r) { return r.address == base + 0xc0 && r.wanted == 10; }),
        "replacement plan includes infinite ammo even when XOR would compare equal");
    auto before = current;
    unsigned samples = 0, commands = 0, limits = 0;
    for (const auto& sample : SchemeFixtures::corpus())
    {
        const auto parsed = parse(sample.file);
        check(static_cast<bool>(parsed), "portable WSC sample accepted");
        if (!parsed)
            continue;
        check(parsed.version == sample.version, "sample header version retained");
        auto desired = diff(parsed.bytes, current);
        check(std::is_sorted(desired.changes.begin(), desired.changes.end(),
                  [](const auto& a, const auto& b) { return a.address < b.address; }),
            "each imported scheme retains file order after filtering unchanged fields");
        check(!desired.changes.empty(), "each sample exercises queued changes");
        commands += desired.changes.size();
        limits += desired.limitations.size();
        ++samples;
        for (const auto& limit : desired.limitations)
            std::printf("corpus limitation %s: %s\n", sample.name, limit.c_str());
        CommandQueue::Queue q;
        check(q.replace(desired.changes), "full sample diff fits bounded queue");
        Bytes server = current;
        std::optional<CommandQueue::Request> sent;
        uint64_t time = 0;
        bool finished = false;
        auto readState = [&](auto& r) {
            return normalize(r.address, read(server, r.address - base, r.width));
        };
        for (unsigned steps = 0; steps < 1200 && (!finished || q.busy()); ++steps)
        {
            q.tick(
                time, readState,
                [&](auto& r) {
                    sent = r;
                    return true;
                },
                [&](auto e, auto&) {
                    if (e == CommandQueue::Event::Finished)
                        finished = true;
                });
            if (sent)
            {
                for (unsigned i = 0; i < sent->width; ++i)
                    server[sent->address - base + i] =
                        static_cast<uint8_t>(sent->wanted >> (8 * i));
                q.received(CommandQueue::Domain::Scheme, readState, {});
                sent.reset();
            }
            time += 500;
        }
        check(!q.busy() && finished, "simulated matching received packets finish each sample");
        check(
            diff(parsed.bytes, server).changes.empty(), "all supported normalized fields converge");
    }
    check(samples == 4 && commands > 0 && limits > 0,
        "all built-in versions exercise both supported changes and limitations");
    check(current == before, "parser and diff never overwrite confirmed input");
    std::printf(
        "built-in corpus: %u schemes, %u supported differences, %u explicit limitations; simulated server only\n",
        samples, commands, limits);
    return failures ? 1 : 0;
}
