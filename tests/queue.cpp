#include "CommandQueue.h"
#include "TeardownGuard.h"
#include <map>
#include <cstdio>
using namespace CommandQueue;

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
        bool closing = false;
        unsigned callbacks = 0;
        {
            TeardownGuard outer(closing);
            check(bool(outer) && closing,
                "teardown excludes UI callbacks before first window operation");
            {
                TeardownGuard nested(closing);
                if (nested)
                    ++callbacks;
                check(!bool(nested) && closing,
                    "reentrant cleanup cannot release outer teardown gate");
            }
            check(closing && callbacks == 0, "nested window callback cannot restart teardown");
        }
        check(!closing, "finished cleanup releases teardown gate");
        {
            TeardownGuard next(closing);
            check(bool(next), "next independent session can clean up normally");
        }
    }
    std::map<uint32_t, uint32_t> state{{1, 0}, {2, 0}};
    std::vector<Request> sent;
    std::vector<Event> events;
    auto read = [&](auto& r) { return state[r.address]; };
    auto send = [&](auto& r) {
        sent.push_back(r);
        return true;
    };
    auto notice = [&](Event e, auto&) { events.push_back(e); };
    Request a{"a", "!a 1", 1, 1}, b{"b", "!b 1", 2, 1};
    Queue q;
    {
        Queue edits;
        auto team = b;
        team.domain = Domain::Team;
        edits.enqueue(a);
        edits.tick(0, read, send, notice);
        edits.enqueue(team);
        edits.enqueue(a);
        check(edits.discardWaiting(Domain::Team) == 1 && edits.active()->domain == Domain::Scheme &&
                  edits.remaining() == 2,
            "priority roster change drops unsent team edits while preserving active command and scheme tail");
        sent.clear();
        events.clear();
    }
    check(q.enqueue(a) && q.enqueue(b), "accept independent intents");
    q.tick(0, read, send, notice);
    check(sent.size() == 1 && state[1] == 0, "sending leaves confirmed state untouched");
    q.tick(2000, read, send, notice);
    check(sent.size() == 1, "no next command before received state");
    q.received(Domain::Scheme, read, notice);
    check(q.busy(), "unmatched update does not acknowledge");
    state[1] = 1;
    q.received(Domain::Team, read, notice);
    check(q.active().has_value(), "wrong domain cannot acknowledge");
    q.received(Domain::Scheme, read, notice);
    q.tick(2001, read, send, notice);
    check(sent.size() == 2, "matching packet unlocks next request");
    state[2] = 1;
    q.received(Domain::Scheme, read, notice);
    q.tick(2501, read, send, notice);
    check(!q.busy() && events.back() == Event::Finished, "finish follows final confirmation");
    q.reset();
    sent.clear();
    state[1] = 0;
    q.enqueue(a);
    q.tick(0, read, send, notice);
    a.wanted = 2;
    a.command = "!a 2";
    q.enqueue(a);
    a.wanted = 3;
    a.command = "!a 3";
    q.enqueue(a);
    check(q.remaining() == 2 && q.requested(1, 1) == 3,
        "coalesce unsent intents while retaining in-flight command");
    state[1] = 1;
    q.received(Domain::Scheme, read, notice);
    q.tick(499, read, send, notice);
    check(sent.size() == 1, "paced after early acknowledgement");
    q.tick(500, read, send, notice);
    check(sent.size() == 2 && sent.back().wanted == 3, "send latest absolute intent");
    q.reject(notice);
    check(!q.busy() && !q.requested(1, 1) && q.failed(), "rejection rolls back all predictions");
    const auto sentBeforeFailure = sent.size();
    q.tick(2000, read, send, notice);
    check(sent.size() == sentBeforeFailure, "rejection never resumes cancelled work on its own");
    auto invalid = a;
    invalid.wanted = 256;
    check(!q.enqueue(invalid) && q.failed(), "invalid intent cannot clear failure");
    state[2] = 0;
    check(q.enqueue(b) && !q.failed(),
        "new explicit click recovers from rejection without slash command");
    q.tick(2001, read, send, notice);
    check(sent.back().address == 2, "recovery sends only new intent, not cancelled import tail");
    q.reset();
    sent.clear();
    a.wanted = 2;
    q.enqueue(a);
    q.tick(0, read, send, notice);
    q.cancel(notice);
    q.enqueue(b);
    q.tick(2000, read, send, notice);
    check(sent.size() == 1 && !q.requested(1, 1),
        "cancel drains outstanding request without predicting it");
    state[1] = 2;
    q.received(Domain::Scheme, read, notice);
    state[2] = 1;
    q.tick(2100, read, send, notice);
    check(sent.size() == 1 && !q.busy(), "pre-send confirmed check skips already applied change");
    q.reset();
    state[1] = 0;
    q.enqueue(a);
    q.tick(0, read, send, notice);
    q.tick(8000, read, send, notice);
    check(q.failed() && !q.busy() && events.back() == Event::Timeout,
        "bounded timeout never resends indefinitely");
    check(q.enqueue(b) && !q.failed(), "new explicit click also recovers from timeout");
    q.reset();
    sent.clear();
    a.generation = 7;
    q.enqueue(a);
    q.tick(0, read, send, notice);
    a.wanted = 4;
    a.command = "!a 4";
    a.generation = 8;
    q.replace({a});
    check(q.requested(1, 1) == 4, "new selection owns prediction");
    q.tick(600, read, send, notice);
    check(sent.size() == 1, "scheme switch drains old command first");
    state[1] = 2;
    uint64_t acknowledgedGeneration = 0;
    q.received(Domain::Scheme, read, [&](auto e, auto& r) {
        if (e == Event::Confirmed)
            acknowledgedGeneration = r.generation;
    });
    q.tick(601, read, send, notice);
    check(sent.size() == 2 && sent.back().wanted == 4, "new selection starts after old ack");
    check(acknowledgedGeneration == 7 && sent.back().generation == 8,
        "old selection ack cannot count as new import progress");
    q.reset();
    check(!q.busy() && !q.requested(1, 1), "session loss hard-clears queue");
    q.enqueue(a);
    q.tick(0, read, [](auto&) { return false; }, notice);
    check(q.failed() && !q.busy() && events.back() == Event::SendFailed,
        "native sender failure terminates");
    q.reset();
    q.enqueue(a);
    q.tick(0, read, send, notice, true);
    check(!q.active(), "map transaction excludes scheme dispatch");
    check(rejection("SYS::ALL:Error: invalid argument") && rejection("SYS::ALL:Unknown command."),
        "known server errors reject");
    check(!rejection("GLB:Other:ALL:Error: invalid argument") &&
              !rejection("SYS:HBC:ALL:Error: invalid argument"),
        "untrusted or local chat cannot reject");
    check(unadjustable("SYS::ALL:Error: This weapon setting is not adjustable.") &&
              !unadjustable("SYS::ALL:Error: Please wait before sending commands.") &&
              !unadjustable("GLB:Other:ALL:Error: This weapon setting is not adjustable."),
        "only exact trusted field refusal permits partial import continuation");
    q.reset();
    sent.clear();
    state[1] = 0;
    state[2] = 0;
    a.wanted = 1;
    a.command = "!a 1";
    q.replace({a, b});
    q.tick(0, read, send, notice);
    q.skipUnsupported(notice);
    check(!q.active() && !q.failed() && q.remaining() == 1 && events.back() == Event::Unsupported &&
              !q.requested(1, 1),
        "unsupported import field rolls back only its prediction");
    q.tick(499, read, send, notice);
    check(sent.size() == 1, "unsupported-field continuation remains paced");
    q.tick(500, read, send, notice);
    check(sent.size() == 2 && sent.back().address == 2,
        "next independent import field survives refusal without retry");
    state[2] = 1;
    q.received(Domain::Scheme, read, notice);
    q.tick(1000, read, send, notice);
    check(!q.busy() && events.back() == Event::Finished && state[1] == 0,
        "partial import ends with refused field unchanged");
    a.wanted = 256;
    check(!q.enqueue(a), "one-byte impossible expected value rejected before sending");
    return failures ? 1 : 0;
}
