#include "music_tool.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cctype>
#include <expected>
#include <memory>
#include <string>

#include "application.h"
#include "board.h"
#include "http.h"
#include "mcp_server.h"
#include "settings.h"

#define TAG "TabymojiMusic"

namespace {

constexpr int kPrepareTimeoutMs = 20000;
constexpr size_t kMaxResponseBytes = 2048;
constexpr uint32_t kPrepareStackSize = 8192;

std::atomic<bool> preparing{false};

std::string UrlEncode(const std::string& in) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : in) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string ProxyKey() {
    Settings settings("music", false);
    return settings.GetString("proxy_key", CONFIG_TABYMOJI_MUSIC_KEY);
}

std::string ProxyBaseUrl() {
    Settings settings("music", false);
    std::string url = settings.GetString("proxy_url", CONFIG_TABYMOJI_MUSIC_PROXY_URL);
    while (!url.empty() && url.back() == '/') {
        url.pop_back();
    }
    return url;
}

// Asks the music server to prepare the track and returns the URL of its stream.
std::expected<std::string, std::string> Prepare(const std::string& base, const std::string& query) {
    auto network = Board::GetInstance().GetNetwork();
    auto http = network ? network->CreateHttp(4) : nullptr;
    if (!http) {
        return std::unexpected("Network unavailable");
    }
    http->SetTimeout(kPrepareTimeoutMs);
    if (auto key = ProxyKey(); !key.empty()) {
        http->SetHeader("Authorization", "Bearer " + key);
    }
    auto opened = http->Open("GET", base + "/api/prepare?q=" + UrlEncode(query));
    if (!opened) {
        return std::unexpected("Could not reach the music server: " + opened.error().ToString());
    }
    auto status = http->GetStatusCode();
    if (!status) {
        http->Close();
        return std::unexpected("Music server did not answer");
    }

    std::string body;
    char buffer[256];
    while (body.size() < kMaxResponseBytes) {
        auto n = http->Read(buffer, sizeof(buffer));
        if (!n || *n == 0) {
            break;
        }
        body.append(buffer, *n);
    }
    http->Close();

    CJsonUniquePtr json(cJSON_Parse(body.c_str()));
    if (*status != 200) {
        auto error = json ? cJSON_GetObjectItem(json.get(), "error") : nullptr;
        ESP_LOGW(TAG, "Music server returned %d: %s", *status, body.c_str());
        return std::unexpected("Music server error " + std::to_string(*status) + ": " +
                               (cJSON_IsString(error) ? error->valuestring : "no details"));
    }
    auto stream = json ? cJSON_GetObjectItem(json.get(), "stream") : nullptr;
    if (!cJSON_IsString(stream)) {
        return std::unexpected("Unexpected response from the music server");
    }
    return base + stream->valuestring;
}

struct Job {
    std::string base;
    std::string query;
};

// Runs in its own task: tool callbacks run in the main task, and waiting for the network
// there would freeze the screen, buttons and audio for seconds.
void PrepareTask(void* arg) {
    std::unique_ptr<Job> job(static_cast<Job*>(arg));
    auto result = Prepare(job->base, job->query);
    auto& app = Application::GetInstance();
    if (result) {
        ESP_LOGI(TAG, "Playing '%s'", job->query.c_str());
        app.PlayMusicUrl(std::move(*result));
    } else {
        ESP_LOGW(TAG, "Music failed: %s", result.error().c_str());
        app.Schedule([message = result.error()]() {
            Application::GetInstance().Alert("Music", message.c_str(), "sad");
        });
    }
    preparing = false;
    vTaskDelete(nullptr);
}

ToolResult PlayMusic(const PropertyList& properties) {
    auto query = properties["query"].value<std::string>();
    if (query.find_first_not_of(" \t\r\n") == std::string::npos) {
        return std::unexpected("Empty music query");
    }
    auto base = ProxyBaseUrl();
    if (base.empty()) {
        return std::unexpected("Music server is not configured on this device");
    }
    if (preparing.exchange(true)) {
        return std::unexpected("Another song is being prepared, try again in a moment");
    }

    auto* job = new Job{std::move(base), query};
    if (xTaskCreate(PrepareTask, "music_prepare", kPrepareStackSize, job, 3, nullptr) != pdPASS) {
        delete job;
        preparing = false;
        return std::unexpected("Not enough memory to start the music");
    }
    return std::string("Playing: ") + query +
           ". Confirm briefly in one short sentence; music starts right after you finish speaking.";
}

}  // namespace

void RegisterTabymojiMusicTool() {
    McpServer::GetInstance().AddTool(
        "self.music.play",
        "Play a song from YouTube on this device's speaker. ALWAYS use this tool for any request to play "
        "music, a song, an artist or a genre; never use any other music or song function. "
        "The query is the song and artist exactly as the user said them, in the user's own language; "
        "never translate it into Chinese. If the user names no song, use a short English genre such "
        "as 'popular music'. The user stops the music by pressing the button or saying the wake word.",
        PropertyList({Property("query", kPropertyTypeString).SetMaxLength(200)}), PlayMusic);
}
