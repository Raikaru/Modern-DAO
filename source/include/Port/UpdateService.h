#pragma once
#include "Port/Timing.h"

namespace dao { namespace port { namespace updater {
enum class State { Stopped, Stopping, Starting, Running, Other };
struct Status
{
    State state = State::Other;
    unsigned code = 0, exitCode = 0, checkpoint = 0;
    Tick waitHint = 0;
};

enum class Outcome
{
    AlreadyActive, Started, ManagerFailed, OpenFailed, QueryFailed, StopTimeout,
    StartFailed, StartTimeout, UnexpectedState
};

struct Report
{
    Outcome outcome;
    Status status;
    unsigned error;
    bool active() const { return outcome == Outcome::AlreadyActive || outcome == Outcome::Started; }
};

class Service
{
  public:
    virtual ~Service() = default;
    virtual bool manager() = 0;
    virtual bool open() = 0;
    virtual bool query(Status &status) = 0;
    virtual bool start() = 0;
    virtual unsigned error() const = 0;
};

constexpr Tick pollInterval(Tick hint)
{
    return hint < 10000 ? 1000 : hint > 100000 ? 10000 : hint / 10;
}

// Measure the timeout from the most recent sign of progress. A poll alone
// does not renew the deadline. The unsigned clock may wrap while asleep.
template <class Clock>
Report ensureRunning(Service &service)
{
    Status status;
    const auto fail = [&](Outcome outcome) { return Report{outcome, status, service.error()}; };
    if (!service.manager())
        return fail(Outcome::ManagerFailed);
    if (!service.open())
        return fail(Outcome::OpenFailed);
    if (!service.query(status))
        return fail(Outcome::QueryFailed);
    if (status.state != State::Stopped && status.state != State::Stopping)
        return {Outcome::AlreadyActive, status, 0};

    for (int phase = 0; phase < 2; ++phase)
    {
        const State pending = phase == 0 ? State::Stopping : State::Starting;
        if (phase == 1)
        {
            if (!service.start())
                return fail(Outcome::StartFailed);
            if (!service.query(status))
                return fail(Outcome::QueryFailed);
        }
        auto lastChange = Clock::ticks();
        auto checkpoint = status.checkpoint;
        while (status.state == pending)
        {
            Clock::delay(pollInterval(status.waitHint));
            if (!service.query(status))
                return fail(Outcome::QueryFailed);
            if (status.state != pending)
                break;
            const auto now = Clock::ticks();
            if (status.checkpoint > checkpoint)
            {
                lastChange = now;
                checkpoint = status.checkpoint;
            }
            else if (elapsed(now, lastChange) > status.waitHint)
                return {phase == 0 ? Outcome::StopTimeout : Outcome::StartTimeout, status, 0};
        }
        if (status.state == State::Running)
            return {phase ? Outcome::Started : Outcome::AlreadyActive, status, 0};
        if (status.state != State::Stopped)
            return {Outcome::UnexpectedState, status, 0};
    }
    return {Outcome::UnexpectedState, status, 0};
}
}}} // namespace dao::port::updater
