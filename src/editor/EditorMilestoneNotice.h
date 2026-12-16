#pragma once

#include <atomic>
#include <future>
#include <string>
#include "BuildUpdate.h"

struct BuildIdentity;

// Editor-only notification. Never updates the installation or local repository.
class EditorMilestoneNotice {
public:
    ~EditorMilestoneNotice();
    void Check(bool manual = false, const std::string& channel = {});
    void Draw(std::string& status, const std::string& channel = {});
    // Presentation is independent of the network check and browser launch.
    enum class Action { None, Notes, Download, Dismiss };
    static Action DrawOffer(const ReleaseUpdateResult& offer, const BuildIdentity& installed);
private:
    using Result = ReleaseUpdateResult;
    static Result Query(const std::atomic<bool>& cancelled, const std::string& channel);
    std::atomic<bool> m_cancelled{false};
    std::future<Result> m_pending;
    Result m_result;
    bool m_manual = false;
    bool m_visible = false;
};
