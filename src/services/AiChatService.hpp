#pragma once

#include "core/ConfigManager.hpp"
#include "services/ProcessRunner.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lbar {

struct AiModelInfo {
  std::string id;
  std::string name;
  std::string description;
  std::string apiFormat = "openai"; // "openai" or "gemini"
  std::string endpoint;
  std::string model;
  std::string keyId;
  std::string icon; // symbolic asset name (e.g., "google-gemini-symbolic")
  bool requiresKey = true;
};

struct AiMessageEntry {
  int id = 0;
  std::string role; // "user", "assistant", "interface"
  std::string modelId;
  std::string content;
  std::string localFilePath;
  bool done = true;
  bool visibleToUser = true;
  bool renderMarkdown = true;
  bool thinkExpanded = true;
};

struct AiCommandSuggestion {
  std::string name;
  std::string displayName;
  std::string description;
};

struct AiTokenCount {
  int input = 0;
  int output = 0;
  int total = 0;
};

class AiChatService {
public:
  explicit AiChatService(ProcessRunner &runner);
  ~AiChatService();

  static bool isSafeChatName(std::string_view name);

  void init(const BarConfig &cfg);
  void syncExtraModels(const std::vector<ExtraAiModel> &extras);

  const std::vector<AiModelInfo> &models() const { return models_; }
  const AiModelInfo &currentModel() const;
  const AiModelInfo *findModel(const std::string &id) const;

  const std::vector<AiMessageEntry> &messages() const { return messages_; }
  const std::string &currentTool() const { return currentTool_; }
  double temperature() const { return temperature_; }
  const AiTokenCount &tokenCount() const { return tokens_; }
  const std::string &pendingFilePath() const { return pendingFilePath_; }
  bool currentModelHasApiKey() const;

  void setModel(const std::string &idOrName);
  bool setTool(const std::string &tool, ConfigManager *cfg = nullptr);
  void setTemperature(double t);
  void setApiKey(const std::string &key);
  void attachFile(const std::string &path);
  void clearMessages();
  void removeMessage(int msgId);
  void toggleMessageMarkdown(int msgId);
  void toggleMessageThink(int msgId);
  void regenerate(int msgId);
  void addMessage(const std::string &content, const std::string &role,
                  bool done = true);
  void handleInput(const std::string &raw, ConfigManager *cfg = nullptr);
  void sendUserMessage(const std::string &text);
  void saveChat(const std::string &name);
  void loadChat(const std::string &name);

  std::vector<AiCommandSuggestion> suggestionsFor(const std::string &input) const;

  // Deterministic snapshot override for headless tests
  void setSnapshotState(std::vector<AiMessageEntry> msgs,
                        const std::string &modelId,
                        const std::string &tool, double temp,
                        AiTokenCount tokens, bool hasKey,
                        const std::string &pendingFile = "");

  std::function<void()> onChanged;
  std::function<void()> onAssistantReply;

private:
  void notify() {
    if (onChanged)
      onChanged();
  }
  void loadKeys();
  void saveKeys();
  void refreshSavedChats();
  std::string apiKeyForModel(const AiModelInfo &m) const;
  void dispatchRequest(int assistantMsgId);
  void addMarkdownTestMessage();

  ProcessRunner &runner_;
  std::vector<AiModelInfo> models_;
  std::vector<AiMessageEntry> messages_;
  std::unordered_map<std::string, std::string> apiKeys_;
  std::vector<std::string> savedChats_;

  std::string currentModelId_ = "gemini-2.5-flash";
  std::string currentTool_ = "functions";
  std::string systemPrompt_;
  std::string pendingFilePath_;
  double temperature_ = 0.5;
  AiTokenCount tokens_{};
  bool snapshotHasKeyOverride_ = false;
  bool snapshotHasKeyValue_ = false;
  int nextMsgId_ = 1;
  std::string keysPath_;
  std::string chatsDir_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace lbar
