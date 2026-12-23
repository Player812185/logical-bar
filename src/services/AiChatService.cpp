#include "services/AiChatService.hpp"

#include "core/Types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace lbar {

namespace {

const std::vector<std::pair<std::string, std::string>> &allTools() {
  static const std::vector<std::pair<std::string, std::string>> kTools = {
      {"functions", "Model can run shell/desktop helper functions"},
      {"search", "Enable web search grounding when supported"},
      {"none", "Plain chat without extra tools"},
  };
  return kTools;
}

const std::vector<std::pair<std::string, std::string>> &allCommands() {
  static const std::vector<std::pair<std::string, std::string>> kCmds = {
      {"attach", "Attach a file. Only works with Gemini."},
      {"model", "Choose model"},
      {"tool", "Set the tool to use for the model."},
      {"prompt", "Set the system prompt for the model."},
      {"key", "Set API key"},
      {"save", "Save chat"},
      {"load", "Load chat"},
      {"clear", "Clear chat history"},
      {"temp", "Set temperature (0..2 Gemini, 0..1 others). Default 0.5."},
      {"test", "Markdown test"},
  };
  return kCmds;
}

std::string curlConfigQuote(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 2);
  out.push_back('"');
  for (char c : s) {
    switch (c) {
    case '\\':
      out += "\\\\";
      break;
    case '"':
      out += "\\\"";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      out.push_back(c);
      break;
    }
  }
  out.push_back('"');
  return out;
}

std::string jsonStrOr(const json &obj, const char *key,
                      const std::string &def = "") {
  if (obj.is_object()) {
    auto it = obj.find(key);
    if (it != obj.end() && it->is_string())
      return it->get<std::string>();
  }
  return def;
}

int jsonIntOr(const json &obj, const char *key, int def) {
  if (obj.is_object()) {
    auto it = obj.find(key);
    if (it != obj.end() && it->is_number_integer())
      return it->get<int>();
  }
  return def;
}

} // namespace

AiChatService::AiChatService(ProcessRunner &runner) : runner_(runner) {}
AiChatService::~AiChatService() { *alive_ = false; }

bool AiChatService::isSafeChatName(std::string_view name) {
  if (name.empty() || name == "." || name == ".." || name.front() == '.')
    return false;
  if (name.find("..") != std::string_view::npos)
    return false;
  for (char c : name) {
    if (c == '/' || c == '\\' || c == '\0')
      return false;
  }
  return true;
}

void AiChatService::init(const BarConfig &cfg) {
  std::string base = stateDir() + "/quickshell/user/ai";
  keysPath_ = base + "/keys.json";
  chatsDir_ = base + "/chats";
  std::error_code ec;
  fs::create_directories(chatsDir_, ec);

  systemPrompt_ = cfg.aiSystemPrompt;
  if (!cfg.aiTool.empty())
    currentTool_ = cfg.aiTool;

  syncExtraModels(cfg.aiExtraModels);
  loadKeys();
  refreshSavedChats();
}

void AiChatService::syncExtraModels(const std::vector<ExtraAiModel> &extras) {
  models_ = {
      {"gemini-2.5-flash", "Gemini 2.5 Flash",
       "Fast multimodal Gemini model from Google", "gemini",
       "https://generativelanguage.googleapis.com/v1beta/models/"
       "gemini-2.5-flash:generateContent",
       "gemini-2.5-flash", "gemini", "google-gemini-symbolic", true},
      {"gemini-2.5-pro", "Gemini 2.5 Pro",
       "Reasoning-focused Gemini model from Google", "gemini",
       "https://generativelanguage.googleapis.com/v1beta/models/"
       "gemini-2.5-pro:generateContent",
       "gemini-2.5-pro", "gemini", "google-gemini-symbolic", true},
      {"gpt-4o-mini", "GPT-4o mini", "Compact fast OpenAI model", "openai",
       "https://api.openai.com/v1/chat/completions", "gpt-4o-mini", "openai",
       "openai-symbolic", true},
      {"mistral-medium", "Mistral Medium", "Mistral AI balanced chat model",
       "openai", "https://api.mistral.ai/v1/chat/completions",
       "mistral-medium-latest", "mistral", "mistral-symbolic", true},
      {"deepseek-r1", "DeepSeek R1", "Open reasoning model via OpenRouter",
       "openai", "https://openrouter.ai/api/v1/chat/completions",
       "deepseek/deepseek-r1:free", "openrouter", "deepseek-symbolic", true},
  };
  for (const auto &e : extras) {
    if (e.model.empty() && e.name.empty())
      continue;
    AiModelInfo m;
    m.id = e.name.empty() ? e.model : e.name;
    m.name = e.name.empty() ? e.model : e.name;
    m.description = e.description;
    m.apiFormat = e.apiFormat.empty() ? "openai" : e.apiFormat;
    m.endpoint = e.endpoint;
    m.model = e.model;
    m.keyId = e.keyId;
    m.icon = e.icon;
    m.requiresKey = e.requiresKey;
    models_.push_back(std::move(m));
  }
  if (!findModel(currentModelId_) && !models_.empty())
    currentModelId_ = models_.front().id;
}

const AiModelInfo *AiChatService::findModel(const std::string &id) const {
  for (const auto &m : models_) {
    if (m.id == id || m.model == id || m.name == id)
      return &m;
  }
  return nullptr;
}

const AiModelInfo &AiChatService::currentModel() const {
  static const AiModelInfo kFallback{"none", "No model", "", "openai", "", "",
                                     "",     "",         false};
  if (const auto *m = findModel(currentModelId_))
    return *m;
  if (!models_.empty())
    return models_.front();
  return kFallback;
}

std::string AiChatService::apiKeyForModel(const AiModelInfo &m) const {
  if (!m.keyId.empty()) {
    auto it = apiKeys_.find(m.keyId);
    if (it != apiKeys_.end() && !it->second.empty())
      return it->second;
    std::string envName = m.keyId;
    std::transform(envName.begin(), envName.end(), envName.begin(),
                   [](unsigned char c) {
                     return static_cast<char>(std::toupper(c));
                   });
    envName += "_API_KEY";
    if (const char *ev = std::getenv(envName.c_str()); ev && *ev)
      return ev;
  }
  return "";
}

bool AiChatService::currentModelHasApiKey() const {
  if (snapshotHasKeyOverride_)
    return snapshotHasKeyValue_;
  const auto &m = currentModel();
  if (!m.requiresKey)
    return true;
  return !apiKeyForModel(m).empty();
}

void AiChatService::loadKeys() {
  std::ifstream f(keysPath_);
  if (!f)
    return;
  try {
    json j = json::parse(f);
    if (j.is_object()) {
      for (auto &[k, v] : j.items()) {
        if (v.is_string())
          apiKeys_[k] = v.get<std::string>();
      }
    }
  } catch (...) {
  }
}

void AiChatService::saveKeys() {
  try {
    std::error_code ec;
    fs::create_directories(fs::path(keysPath_).parent_path(), ec);
    json j = json::object();
    for (const auto &[k, v] : apiKeys_)
      j[k] = v;
    std::string tmpPath = keysPath_ + ".tmp";
    {
      std::ofstream f(tmpPath);
      if (!f.is_open())
        return;
      f << j.dump(2);
      f.flush();
      if (!f.good()) {
        f.close();
        fs::remove(tmpPath, ec);
        return;
      }
    }
    chmod(tmpPath.c_str(), 0600);
    fs::rename(tmpPath, keysPath_, ec);
    chmod(keysPath_.c_str(), 0600);
  } catch (...) {
  }
}

void AiChatService::refreshSavedChats() {
  savedChats_.clear();
  std::error_code ec;
  if (!fs::is_directory(chatsDir_, ec))
    return;
  for (const auto &ent : fs::directory_iterator(chatsDir_, ec)) {
    if (ent.is_regular_file() && ent.path().extension() == ".json")
      savedChats_.push_back(ent.path().stem().string());
  }
  std::sort(savedChats_.begin(), savedChats_.end());
}

void AiChatService::setModel(const std::string &idOrName) {
  if (const auto *m = findModel(idOrName)) {
    currentModelId_ = m->id;
    addMessage("Model set to **" + m->name + "**", "interface");
  } else {
    addMessage("Unknown model: " + idOrName, "interface");
  }
}

bool AiChatService::setTool(const std::string &tool, ConfigManager *cfg) {
  for (const auto &[name, desc] : allTools()) {
    if (name == tool) {
      currentTool_ = tool;
      if (cfg)
        cfg->setAiTool(tool);
      notify();
      return true;
    }
  }
  addMessage("Unknown tool: " + tool, "interface");
  return false;
}

void AiChatService::setTemperature(double t) {
  double maxT = (currentModel().apiFormat == "gemini") ? 2.0 : 1.0;
  temperature_ = std::clamp(t, 0.0, maxT);
  char buf[64];
  std::snprintf(buf, sizeof(buf), "Temperature set to **%.1f**", temperature_);
  addMessage(buf, "interface");
}

void AiChatService::setApiKey(const std::string &key) {
  const auto &m = currentModel();
  if (m.keyId.empty()) {
    addMessage("Current model does not use an API key.", "interface");
    return;
  }
  apiKeys_[m.keyId] = key;
  saveKeys();
  addMessage("API key saved for `" + m.keyId + "`.", "interface");
}

void AiChatService::attachFile(const std::string &path) {
  pendingFilePath_ = path;
  notify();
}

void AiChatService::clearMessages() {
  messages_.clear();
  tokens_ = {};
  pendingFilePath_.clear();
  notify();
}

void AiChatService::removeMessage(int msgId) {
  messages_.erase(std::remove_if(messages_.begin(), messages_.end(),
                                 [msgId](const AiMessageEntry &e) {
                                   return e.id == msgId;
                                 }),
                  messages_.end());
  notify();
}

void AiChatService::toggleMessageMarkdown(int msgId) {
  for (auto &m : messages_) {
    if (m.id == msgId) {
      m.renderMarkdown = !m.renderMarkdown;
      notify();
      return;
    }
  }
}

void AiChatService::toggleMessageThink(int msgId) {
  for (auto &m : messages_) {
    if (m.id == msgId) {
      m.thinkExpanded = !m.thinkExpanded;
      notify();
      return;
    }
  }
}

void AiChatService::addMessage(const std::string &content,
                               const std::string &role, bool done) {
  AiMessageEntry e;
  e.id = nextMsgId_++;
  e.role = role;
  e.modelId = currentModelId_;
  e.content = content;
  e.done = done;
  messages_.push_back(std::move(e));
  notify();
}

void AiChatService::addMarkdownTestMessage() {
  addMessage(
      "<think>\n"
      "A longer think block to test revealing animation and clean rendering "
      "inside logical-bar.\n"
      "</think>\n"
      "## Markdown test\n"
      "### Formatting\n"
      "- *Italic*, `Monospace`, **Bold**, [Link](https://example.com)\n\n"
      "### Table\n\n"
      "| | Quickshell | logical-bar |\n"
      "|---|---|---|\n"
      "| UI Toolkit | Qt | Cairo + Pango |\n"
      "| Language | QML | C++20 |\n"
      "| Theme | Material 3 | Material 3 |\n\n"
      "### Code block\n\n"
      "```cpp\n"
      "#include <iostream>\n"
      "int main() {\n"
      "    std::cout << \"Hello logical-bar!\\n\";\n"
      "}\n"
      "```\n\n"
      "### LaTeX\n\n"
      "Inline: $\\frac{1}{2} = \\frac{2}{4}$\n\n"
      "$$\\int_0^\\infty e^{-x^2} dx = \\frac{\\sqrt{\\pi}}{2}$$\n",
      "interface");
}

void AiChatService::handleInput(const std::string &raw, ConfigManager *cfg) {
  std::string t = trimCopy(raw);
  if (t.empty())
    return;
  if (t[0] == '/') {
    std::istringstream ss(t.substr(1));
    std::string cmd;
    ss >> cmd;
    std::string rest;
    std::getline(ss, rest);
    rest = trimCopy(rest);

    if (cmd == "clear") {
      clearMessages();
    } else if (cmd == "model") {
      if (rest.empty())
        addMessage("Current model: **" + currentModel().name + "**",
                   "interface");
      else
        setModel(rest);
    } else if (cmd == "tool") {
      if (rest.empty() || rest == "get")
        addMessage("Usage: `/tool TOOL_NAME` (current: `" + currentTool_ + "`)",
                   "interface");
      else if (setTool(rest, cfg))
        addMessage("Tool set to: `" + rest + "`", "interface");
    } else if (cmd == "prompt") {
      if (rest.empty() || rest == "get") {
        addMessage(systemPrompt_.empty() ? "No system prompt set."
                                         : ("System prompt:\n> " + systemPrompt_),
                   "interface");
      } else {
        systemPrompt_ = rest;
        addMessage("System prompt updated.", "interface");
      }
    } else if (cmd == "temp") {
      if (rest.empty() || rest == "get") {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Temperature: **%.1f**", temperature_);
        addMessage(buf, "interface");
      } else {
        try {
          setTemperature(std::stod(rest));
        } catch (...) {
          addMessage("Invalid temperature value.", "interface");
        }
      }
    } else if (cmd == "key") {
      if (rest == "get") {
        addMessage(currentModelHasApiKey() ? "API key is set."
                                           : "No API key set.",
                   "interface");
      } else if (!rest.empty()) {
        setApiKey(rest);
      } else {
        addMessage("Usage: `/key YOUR_API_KEY`", "interface");
      }
    } else if (cmd == "save") {
      if (rest.empty())
        addMessage("Usage: `/save CHAT_NAME`", "interface");
      else
        saveChat(rest);
    } else if (cmd == "load") {
      if (rest.empty())
        addMessage("Usage: `/load CHAT_NAME`", "interface");
      else
        loadChat(rest);
    } else if (cmd == "attach") {
      attachFile(rest);
    } else if (cmd == "test") {
      addMarkdownTestMessage();
    } else {
      addMessage("Unknown command: `" + cmd + "`", "interface");
    }
    return;
  }
  sendUserMessage(t);
}

void AiChatService::sendUserMessage(const std::string &text) {
  AiMessageEntry user;
  user.id = nextMsgId_++;
  user.role = "user";
  user.modelId = currentModelId_;
  user.content = text;
  user.localFilePath = pendingFilePath_;
  user.done = true;
  messages_.push_back(std::move(user));
  pendingFilePath_.clear();

  AiMessageEntry reply;
  reply.id = nextMsgId_++;
  reply.role = "assistant";
  reply.modelId = currentModelId_;
  reply.content.clear();
  reply.done = false;
  int replyId = reply.id;
  messages_.push_back(std::move(reply));
  notify();

  dispatchRequest(replyId);
}

void AiChatService::regenerate(int msgId) {
  for (auto &m : messages_) {
    if (m.id == msgId && m.role == "assistant") {
      m.content.clear();
      m.done = false;
      notify();
      dispatchRequest(msgId);
      return;
    }
  }
}

void AiChatService::dispatchRequest(int assistantMsgId) {
  const auto m = currentModel();
  std::string key = apiKeyForModel(m);
  if (m.requiresKey && key.empty()) {
    for (auto &e : messages_) {
      if (e.id == assistantMsgId) {
        e.content = "No API key configured for **" + m.name +
                    "**. Run `/key YOUR_API_KEY` to get started.";
        e.done = true;
      }
    }
    notify();
    return;
  }

  std::string cmd;
  if (m.apiFormat == "gemini") {
    json contents = json::array();
    for (const auto &e : messages_) {
      if (e.id == assistantMsgId || e.role == "interface")
        continue;
      contents.push_back(
          {{"role", e.role == "assistant" ? "model" : "user"},
           {"parts", json::array({{{"text", e.content}}})}});
    }
    json payload = {
        {"contents", contents},
        {"generationConfig", {{"temperature", temperature_}}},
    };
    if (!systemPrompt_.empty()) {
      payload["systemInstruction"] = {
          {"parts", json::array({{{"text", systemPrompt_}}})}};
    }
    std::string url = m.endpoint + "?key=" + key;
    cmd = "url = " + curlConfigQuote(url) +
          "\nheader = \"Content-Type: application/json\"\n"
          "data-binary = " +
          curlConfigQuote(payload.dump()) + "\n";
  } else {
    json msgs = json::array();
    if (!systemPrompt_.empty())
      msgs.push_back({{"role", "system"}, {"content", systemPrompt_}});
    for (const auto &e : messages_) {
      if (e.id == assistantMsgId || e.role == "interface")
        continue;
      msgs.push_back({{"role", e.role}, {"content", e.content}});
    }
    json payload = {
        {"model", m.model},
        {"messages", msgs},
        {"temperature", temperature_},
    };
    cmd = "url = " + curlConfigQuote(m.endpoint) +
          "\nheader = \"Content-Type: application/json\"\n";
    if (!key.empty())
      cmd += "header = " + curlConfigQuote("Authorization: Bearer " + key) +
             "\n";
    cmd += "data-binary = " + curlConfigQuote(payload.dump()) + "\n";
  }

  bool isGemini = (m.apiFormat == "gemini");
  auto alive = alive_;
  runner_.runAsyncWithStdin(
      {"curl", "-sS", "--max-time", "60", "-K", "-"}, std::move(cmd),
      [this, alive, assistantMsgId, isGemini](int code, std::string out) {
        if (!*alive)
          return;
        std::string text;
        if (code != 0 || out.empty()) {
          text = "Request failed (exit code " + std::to_string(code) + ").";
        } else {
          try {
            json j = json::parse(out);
            if (isGemini) {
              if (j.contains("candidates") && j["candidates"].is_array() &&
                  !j["candidates"].empty() && j["candidates"][0].is_object()) {
                const auto &cand0 = j["candidates"][0];
                if (cand0.contains("content") && cand0["content"].is_object() &&
                    cand0["content"].contains("parts") &&
                    cand0["content"]["parts"].is_array()) {
                  for (const auto &p : cand0["content"]["parts"]) {
                    text += jsonStrOr(p, "text");
                  }
                } else {
                  std::string reason = jsonStrOr(cand0, "finishReason");
                  if (!reason.empty())
                    text = "Blocked by safety/filter (" + reason + ").";
                }
              } else if (j.contains("error") && j["error"].is_object()) {
                std::string msg = jsonStrOr(j["error"], "message");
                if (!msg.empty())
                  text = "API error: " + msg;
              }
              if (j.contains("usageMetadata") &&
                  j["usageMetadata"].is_object()) {
                const auto &u = j["usageMetadata"];
                tokens_.input = jsonIntOr(u, "promptTokenCount", tokens_.input);
                tokens_.output =
                    jsonIntOr(u, "candidatesTokenCount", tokens_.output);
                tokens_.total = jsonIntOr(u, "totalTokenCount",
                                          tokens_.input + tokens_.output);
              }
            } else {
              if (j.contains("choices") && j["choices"].is_array() &&
                  !j["choices"].empty() && j["choices"][0].is_object() &&
                  j["choices"][0].contains("message") &&
                  j["choices"][0]["message"].is_object()) {
                text = jsonStrOr(j["choices"][0]["message"], "content");
              } else if (j.contains("error") && j["error"].is_object()) {
                std::string msg = jsonStrOr(j["error"], "message");
                if (!msg.empty())
                  text = "API error: " + msg;
              }
              if (j.contains("usage") && j["usage"].is_object()) {
                const auto &u = j["usage"];
                tokens_.input = jsonIntOr(u, "prompt_tokens", tokens_.input);
                tokens_.output =
                    jsonIntOr(u, "completion_tokens", tokens_.output);
                tokens_.total =
                    jsonIntOr(u, "total_tokens", tokens_.input + tokens_.output);
              }
            }
          } catch (...) {
            text = "Failed to parse response.";
          }
        }
        if (text.empty())
          text = "(empty response)";
        for (auto &e : messages_) {
          if (e.id == assistantMsgId) {
            e.content = text;
            e.done = true;
            break;
          }
        }
        if (onAssistantReply)
          onAssistantReply();
        notify();
      });
}

void AiChatService::saveChat(const std::string &name) {
  if (!isSafeChatName(name)) {
    addMessage("Invalid chat name.", "interface");
    return;
  }
  std::string path = chatsDir_ + "/" + name + ".json";
  std::string tmpPath = path + ".tmp";
  try {
    std::error_code ec;
    fs::create_directories(chatsDir_, ec);
    json arr = json::array();
    for (const auto &e : messages_) {
      arr.push_back({{"role", e.role},
                     {"model", e.modelId},
                     {"content", e.content}});
    }
    {
      std::ofstream f(tmpPath);
      if (!f.is_open()) {
        addMessage("Failed to save chat.", "interface");
        return;
      }
      f << arr.dump(2);
      f.flush();
      if (!f.good()) {
        f.close();
        fs::remove(tmpPath, ec);
        addMessage("Failed to save chat.", "interface");
        return;
      }
    }
    fs::rename(tmpPath, path, ec);
    if (ec) {
      fs::remove(tmpPath, ec);
      addMessage("Failed to save chat.", "interface");
      return;
    }
    refreshSavedChats();
    addMessage("Saved chat to `" + name + "`.", "interface");
  } catch (...) {
    addMessage("Failed to save chat.", "interface");
  }
}

void AiChatService::loadChat(const std::string &name) {
  if (!isSafeChatName(name)) {
    addMessage("Invalid chat name.", "interface");
    return;
  }
  std::string path = chatsDir_ + "/" + name + ".json";
  std::ifstream f(path);
  if (!f) {
    addMessage("Chat not found: `" + name + "`.", "interface");
    return;
  }
  try {
    json arr = json::parse(f);
    if (arr.is_array()) {
      messages_.clear();
      for (const auto &item : arr) {
        if (!item.is_object())
          continue;
        AiMessageEntry e;
        e.id = nextMsgId_++;
        e.role = jsonStrOr(item, "role", "user");
        e.modelId = jsonStrOr(item, "model", currentModelId_);
        e.content = jsonStrOr(item, "content");
        e.done = true;
        messages_.push_back(std::move(e));
      }
      notify();
    }
  } catch (...) {
    addMessage("Failed to load chat.", "interface");
  }
}

std::vector<AiCommandSuggestion>
AiChatService::suggestionsFor(const std::string &input) const {
  std::vector<AiCommandSuggestion> out;
  if (input.empty() || input[0] != '/')
    return out;
  std::string lower = toLowerCopy(input);
  if (lower.rfind("/model", 0) == 0) {
    std::string q = trimCopy(lower.substr(6));
    for (const auto &m : models_) {
      if (q.empty() || toLowerCopy(m.id).find(q) != std::string::npos ||
          toLowerCopy(m.name).find(q) != std::string::npos) {
        out.push_back({"/model " + m.id, m.name, m.description});
      }
    }
    return out;
  }
  if (lower.rfind("/tool", 0) == 0) {
    std::string q = trimCopy(lower.substr(5));
    for (const auto &[name, desc] : allTools()) {
      if (q.empty() || name.find(q) != std::string::npos)
        out.push_back({"/tool " + name, name, desc});
    }
    return out;
  }
  if (lower.rfind("/save", 0) == 0 || lower.rfind("/load", 0) == 0) {
    bool isSave = (lower.rfind("/save", 0) == 0);
    std::string pfx = isSave ? "/save " : "/load ";
    std::string q = trimCopy(lower.substr(5));
    for (const auto &c : savedChats_) {
      if (q.empty() || toLowerCopy(c).find(q) != std::string::npos)
        out.push_back({pfx + c, c, (isSave ? "Save to " : "Load ") + c});
    }
    return out;
  }
  std::string q = lower.substr(1);
  for (const auto &[name, desc] : allCommands()) {
    if (name.rfind(q, 0) == 0)
      out.push_back({"/" + name, "/" + name, desc});
  }
  return out;
}

void AiChatService::setSnapshotState(std::vector<AiMessageEntry> msgs,
                                     const std::string &modelId,
                                     const std::string &tool, double temp,
                                     AiTokenCount tokens, bool hasKey,
                                     const std::string &pendingFile) {
  messages_ = std::move(msgs);
  currentModelId_ = modelId;
  currentTool_ = tool;
  temperature_ = temp;
  tokens_ = tokens;
  snapshotHasKeyOverride_ = true;
  snapshotHasKeyValue_ = hasKey;
  pendingFilePath_ = pendingFile;
}

} // namespace lbar
