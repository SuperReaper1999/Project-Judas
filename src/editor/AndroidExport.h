#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Copy through the editor's normal save-before-export prompt. Never source
// a tool path or signing preference from an opened project.
struct AndroidExport {
    bool bundle = false;
    std::string output, bundletool;

    std::vector<std::string> Arguments(const std::filesystem::path& root,
                                       const std::filesystem::path& bin,
                                       const std::string& project,
                                       const std::string& channel) const {
        std::vector<std::string> args{
            "-E", "-s", "-B", (root / "tools/build_android.py").string(), project,
            "--exporter", (bin / "judas_export").string(),
            "--desktop-runtime", (bin / "judas").string(),
            "--channel", channel, "--output", output,
            "--format", bundle ? "aab" : "apk"};
        if (bundle) {
            args.push_back("--bundletool");
            args.push_back(bundletool);
        }
        return args;
    }
};
