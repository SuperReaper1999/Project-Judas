#include "EditorMilestoneNotice.h"
#include "BuildIdentity.h"
#include "EditorDesign.h"
#include "EditorVisuals.h"
#include "ToolProcess.h"
#include <imgui.h>
#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>

EditorMilestoneNotice::~EditorMilestoneNotice() {
    m_cancelled = true;
    if (m_pending.valid()) m_pending.wait();
}

EditorMilestoneNotice::Result EditorMilestoneNotice::Query(const std::atomic<bool>& cancelled, const std::string& channel) {
    Result result;
    const auto& identity = GetBuildIdentity();
    if (cancelled) return result;
    const auto endpoint = ReleaseManifestEndpoint(channel);
    if (endpoint.empty()) {
        result.diagnostic = "Select an explicit release channel in Editor preferences";
        return result;
    }
    std::string response, error;
    const auto curl = SystemHttpsProbeExecutable();
    if (curl.empty()) {
        result.diagnostic = "Update check unavailable (system HTTPS utility unavailable)";
        return result;
    }
    if (!CaptureToolOutput(curl, {"--disable", "--proto", "=https", "--proto-redir", "=https",
        "--tlsv1.2", "--fail", "--silent", "--location", "--max-redirs", "3", "--connect-timeout", "3",
        "--max-time", "6", "--max-filesize", "262144", "--header", "Accept: application/vnd.github+json",
        "--header", "User-Agent: Project-Judas-Update-Notice", endpoint}, response, error,
        std::chrono::milliseconds(7000), 262144)) {
        result.diagnostic = "Update check unavailable (channel not published yet, offline, service limit, or HTTPS utility unavailable)";
        return result;
    }
    if (cancelled) return result;
    return ParseReleaseUpdate(response, identity.version, channel, identity.platform,
        std::strcmp(identity.architecture, "AMD64") == 0 ? "x86_64" : identity.architecture);
}

void EditorMilestoneNotice::Check(bool manual, const std::string& requestedChannel) {
    if (m_pending.valid()) { m_manual = m_manual || manual; return; }
    m_manual = manual;
    const auto channel = requestedChannel.empty() ? std::string(GetBuildIdentity().channel) : requestedChannel;
    m_pending = std::async(std::launch::async, [this, channel] {
        try { return Query(m_cancelled, channel); } catch (...) { return Result{}; }
    });
}

void EditorMilestoneNotice::Draw(std::string& status, const std::string& channel) {
    if (m_pending.valid() && m_pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        m_result = m_pending.get();
        m_visible = m_result.valid && m_result.newer;
        if (m_manual) status = m_result.diagnostic.empty() ? "Update check unavailable" : m_result.diagnostic;
    }
    const auto selected = channel.empty() ? std::string(GetBuildIdentity().channel) : channel;
    if (m_result.channel != selected) m_visible = false;
    if (!m_visible) return;
    switch (DrawOffer(m_result, GetBuildIdentity())) {
    case Action::Notes: SDL_OpenURL(m_result.notesUrl.c_str()); break;
    case Action::Download: SDL_OpenURL(m_result.downloadUrl.c_str()); break;
    case Action::Dismiss: m_visible = false; break;
    case Action::None: break;
    }
}

EditorMilestoneNotice::Action EditorMilestoneNotice::DrawOffer(const ReleaseUpdateResult& offer,
                                                               const BuildIdentity& installed) {
    using EditorDesign::Tone;
    const auto* viewport = ImGui::GetMainViewport();
    const auto& style = ImGui::GetStyle();
    const float scale = ImGui::GetIO().FontGlobalScale;
    const float margin = std::floor(12 * scale);
    const float width = std::floor(std::min(560 * scale, viewport->WorkSize.x - 2 * margin));
    const float maxHeight = viewport->WorkSize.y - 2 * margin;
    const float inner = width - 2 * style.WindowPadding.x;
    const float gap = style.ItemSpacing.y;
    const float line = ImGui::GetTextLineHeight();
    const float buttonHeight = std::ceil(std::max(32 * scale, ImGui::GetFrameHeight()));
    const auto buttonWidth = [&](const char* label, ImFont* font) {
        return std::ceil(font->CalcTextSizeA(line, INFINITY, 0, label).x) + 2 * style.FramePadding.x;
    };
    constexpr auto notes = "Release notes", download = "Download (browser)", dismiss = "Dismiss";
    const float rightWidth = buttonWidth(download, EditorVisuals::HeadingFont()) +
        style.ItemSpacing.x + buttonWidth(dismiss, ImGui::GetFont());
    const bool stack = buttonWidth(notes, ImGui::GetFont()) + style.ItemSpacing.x + rightWidth > inner;
    const float footerHeight = (stack ? 3 : 1) * (buttonHeight + gap);
    const float chrome = ImGui::GetFrameHeight() + 2 * style.WindowPadding.y + footerHeight;
    if (inner <= 0 || maxHeight <= chrome) return Action::None; // Minimized.

    const std::string versions = "Available  " + offer.version + "  [" + offer.channel +
        "]      Installed  " + installed.version;
    const std::string details = std::string("Current build  ") + installed.buildId +
        "\nDownload opens in your browser and leaves your installation unchanged."
        "\nVerify SHA-256 with release_manifest.py before extracting.\n" + offer.sha256;
    const auto wrappedHeight = [&](const std::string& text, float wrap) {
        return std::ceil(ImGui::CalcTextSize(text.c_str(), nullptr, false, std::max(1.f, wrap)).y);
    };
    // Keep the buttons in the parent even when a small work area or a very
    // long version forces the build and verification details into the scroller.
    const float headerHeight = wrappedHeight(versions, inner) + gap;
    const float detailsHeight = wrappedHeight(details, inner) + gap;
    const float minBody = 3 * line + 2 * style.WindowPadding.y;
    const bool pinHeader = chrome + headerHeight + minBody <= maxHeight;
    const bool pinDetails = chrome + headerHeight + detailsHeight + minBody <= maxHeight;
    const float noteWidth = inner - 2 * style.WindowPadding.x - style.ScrollbarSize;
    const float body = std::max(minBody, std::min(20 * line, wrappedHeight(offer.notes, noteWidth)) +
                                          2 * style.WindowPadding.y);
    const float height = std::floor(std::min(maxHeight, chrome + headerHeight + detailsHeight + body));
    const float top = std::min(75 * scale, viewport->WorkSize.y - height - margin);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::SetNextWindowPos({viewport->WorkPos.x + viewport->WorkSize.x - width - margin,
                             viewport->WorkPos.y + top});
    ImGui::SetNextWindowSize({width, height});
    bool open = true;
    Action action = Action::None;
    if (ImGui::Begin("Judas update available", &open, ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (pinHeader) ImGui::TextWrapped("%s", versions.c_str());
        const float reserved = footerHeight + (pinDetails ? detailsHeight : 0);
        if (ImGui::BeginChild("##release-body", {0, -reserved}, ImGuiChildFlags_Borders)) {
            if (ImGui::IsWindowAppearing()) ImGui::SetScrollY(0);
            if (!pinHeader) ImGui::TextWrapped("%s", versions.c_str());
            ImGui::TextWrapped("%s", offer.notes.c_str());
            if (!pinDetails) ImGui::TextWrapped("%s", details.c_str());
        }
        ImGui::EndChild();
        if (pinDetails) ImGui::TextWrapped("%s", details.c_str());
        const ImVec2 size{stack ? inner : 0, buttonHeight};
        if (EditorDesign::ActionButton(notes, Tone::Secondary, size)) action = Action::Notes;
        if (!stack) ImGui::SameLine(style.WindowPadding.x + inner - rightWidth);
        if (EditorDesign::ActionButton(download, Tone::Primary, size)) action = Action::Download;
        if (!stack) ImGui::SameLine();
        if (EditorDesign::ActionButton(dismiss, Tone::Quiet, size)) action = Action::Dismiss;
    }
    ImGui::End();
    return open ? action : Action::Dismiss;
}
