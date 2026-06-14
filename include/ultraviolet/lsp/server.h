#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "llvm/Support/JSON.h"

#include "01_project/target_profile.h"
#include "04_analysis/language_service/facts.h"
#include "ultraviolet/lsp/diagnostic_adapter.h"
#include "ultraviolet/lsp/json_rpc.h"
#include "06_driver/tooling/analysis.h"
#include "06_driver/tooling/document_store.h"

namespace ultraviolet::lsp {

namespace tooling = ultraviolet::driver::tooling;

struct TargetProfileSetting;

struct LspServerOptions {
  std::optional<std::filesystem::path> log_file;
  std::optional<project::TargetProfile> target_profile;
};

class LspServer {
 public:
  explicit LspServer(LspServerOptions options = {});
  ~LspServer();
  int Run();

 private:
  enum class TraceMode {
    Off,
    Messages,
    Verbose,
  };

  struct ProjectSnapshot {
    tooling::ToolingAnalysisOptions options;
    tooling::AnalysisSnapshot snapshot;
  };
  struct PendingAnalysis {
    std::string root_key;
    std::uint64_t generation = 0;
    tooling::ToolingAnalysisOptions options;
    std::vector<tooling::DocumentOverlay> overlays;
  };

  void HandleMessage(const llvm::json::Object& message);
  void HandleRequest(const llvm::json::Object& message,
                     const llvm::json::Value& id,
                     llvm::StringRef method);
  void HandleResponse(const llvm::json::Object& message,
                      const llvm::json::Value& id);
  void HandleNotification(const llvm::json::Object& message,
                          llvm::StringRef method);

  llvm::json::Value HandleInitialize(const llvm::json::Object* params);
  llvm::json::Value HandleDocumentSymbol(const llvm::json::Object* params);
  llvm::json::Value HandleHover(const llvm::json::Object* params);
  llvm::json::Value HandleDeclaration(const llvm::json::Object* params);
  llvm::json::Value HandleDefinition(const llvm::json::Object* params);
  llvm::json::Value HandleImplementation(const llvm::json::Object* params);
  std::optional<llvm::json::Value> HandleModulePathHover(
      const llvm::json::Object* params);
  std::optional<llvm::json::Value> HandleModulePathLocation(
      const llvm::json::Object* params,
      bool location_link_support);
  llvm::json::Value HandleResolvedSymbolLocation(
      const llvm::json::Object* params,
      bool require_type_symbol,
      bool location_link_support);
  llvm::json::Value HandleSemanticTokens(const llvm::json::Object* params);
  llvm::json::Value HandleSemanticTokensDelta(
      const llvm::json::Object* params);
  llvm::json::Value HandleSemanticTokensRange(const llvm::json::Object* params);
  llvm::json::Object ComputeSemanticTokensResult(
      const std::filesystem::path& path) const;
  void StoreSemanticTokenResult(const std::string& result_id,
                                const llvm::json::Array& data);
  llvm::json::Value HandleTypeDefinition(const llvm::json::Object* params);
  llvm::json::Value HandlePrepareTypeHierarchy(
      const llvm::json::Object* params);
  llvm::json::Value HandleTypeHierarchySupertypes(
      const llvm::json::Object* params);
  llvm::json::Value HandleTypeHierarchySubtypes(
      const llvm::json::Object* params);
  llvm::json::Value HandleMoniker(const llvm::json::Object* params);
  llvm::json::Value HandleDocumentLink(const llvm::json::Object* params);
  llvm::json::Value HandleDocumentLinkResolve(
      const llvm::json::Object* params);
  llvm::json::Value HandleWorkspaceSymbol(const llvm::json::Object* params);
  llvm::json::Value HandleWorkspaceSymbolResolve(
      const llvm::json::Object* params);
  llvm::json::Value HandleDocumentHighlight(const llvm::json::Object* params);
  llvm::json::Value HandleLinkedEditingRange(const llvm::json::Object* params);
  llvm::json::Value HandleReferences(const llvm::json::Object* params);
  llvm::json::Value HandleCompletion(const llvm::json::Object* params);
  llvm::json::Value HandleCompletionItemResolve(
      const llvm::json::Object* params);
  llvm::json::Value HandleTextDocumentDiagnostic(
      const llvm::json::Object* params);
  llvm::json::Value HandleWorkspaceDiagnostic(const llvm::json::Object* params);
  llvm::json::Value HandleCodeAction(const llvm::json::Object* params);
  llvm::json::Value HandleCodeActionResolve(
      const llvm::json::Object* params);
  llvm::json::Value HandleCodeLens(const llvm::json::Object* params);
  llvm::json::Value HandleCodeLensResolve(const llvm::json::Object* params);
  llvm::json::Value HandleWillChangeFiles(const llvm::json::Object* params);
  llvm::json::Value HandlePrepareRename(const llvm::json::Object* params);
  llvm::json::Value HandleRename(const llvm::json::Object* params);
  llvm::json::Value HandleSignatureHelp(const llvm::json::Object* params);
  llvm::json::Value HandleInlayHint(const llvm::json::Object* params);
  llvm::json::Value HandleInlayHintResolve(
      const llvm::json::Object* params);
  llvm::json::Value HandleFoldingRange(const llvm::json::Object* params);
  llvm::json::Value HandleSelectionRange(const llvm::json::Object* params);
  llvm::json::Value HandleWillSaveWaitUntil(const llvm::json::Object* params);
  llvm::json::Value HandleFormatting(const llvm::json::Object* params);
  llvm::json::Value HandleRangeFormatting(const llvm::json::Object* params);
  llvm::json::Value HandleOnTypeFormatting(const llvm::json::Object* params);
  llvm::json::Value HandlePrepareCallHierarchy(const llvm::json::Object* params);
  llvm::json::Value HandleCallHierarchyIncomingCalls(
      const llvm::json::Object* params);
  llvm::json::Value HandleCallHierarchyOutgoingCalls(
      const llvm::json::Object* params);

  void DidOpen(const llvm::json::Object* params);
  void DidChange(const llvm::json::Object* params);
  void DidSave(const llvm::json::Object* params);
  void DidClose(const llvm::json::Object* params);
  void DidChangeConfiguration(const llvm::json::Object* params);
  void DidChangeWorkspaceFolders(const llvm::json::Object* params);
  void DidChangeProjectFiles();
  void DidCancelRequest(const llvm::json::Object* params);
  void DidSetTrace(const llvm::json::Object* params);
  bool ApplyTargetProfileSetting(const TargetProfileSetting& setting);

  void AnalyzeAndPublish();
  void ScheduleProjectAnalysis(const std::filesystem::path& project_root);
  void ScheduleProjectAnalysisForPath(const std::filesystem::path& path);
  void AnalyzePathOrPublishNoManifest(const std::string& uri,
                                      const std::filesystem::path& path);
  void AnalysisWorkerLoop();
  void StopAnalysisWorker();
  void PublishDiagnosticsForOverlays(
      const std::vector<tooling::DocumentOverlay>& overlays,
      const tooling::AnalysisSnapshot& snapshot);
  void PublishDiagnosticsForOpenDocuments();
  void PublishDiagnosticsForUri(const std::string& uri);
  void PublishNoManifestDiagnostic(const std::string& uri,
                                   const std::filesystem::path& path);
  void AttachPublishDiagnosticVersion(llvm::json::Object& params,
                                      const std::string& uri) const;
  void SendResponse(const llvm::json::Value& id, llvm::json::Value result);
  void SendError(const llvm::json::Value& id, int code, std::string message);
  std::string SendRequest(std::string method, llvm::json::Value params);
  void SendNotification(std::string method, llvm::json::Value params);
  void SendTraceLog(std::string message, std::string verbose = {});
  void RegisterWatchedFileNotifications();
  void RequestWorkspaceConfiguration();
  void RequestClientRefreshes();
  void Log(std::string_view message);

  std::optional<std::filesystem::path> PathFromTextDocument(
      const llvm::json::Object* params) const;
  std::string TextForPath(const std::filesystem::path& path) const;
  std::optional<std::filesystem::path> ManifestRootForPath(
      const std::filesystem::path& path) const;
  std::vector<tooling::DocumentOverlay> OverlaysForRoot(
      const std::filesystem::path& root) const;
  std::shared_ptr<const ProjectSnapshot> SnapshotForPath(
      const std::filesystem::path& path) const;
  std::vector<std::shared_ptr<const ProjectSnapshot>> ProjectSnapshots() const;
  llvm::json::Object DiagnosticReportForPath(
      const std::filesystem::path& path,
      std::optional<std::string> previous_result_id) const;
  llvm::json::Object DiagnosticReportForPath(
      const std::filesystem::path& path,
      std::optional<std::string> previous_result_id,
      DiagnosticTextCache* text_cache) const;
  llvm::json::Object WorkspaceDiagnosticReportForPath(
      const std::filesystem::path& path,
      const std::unordered_map<std::string, std::string>& previous_result_ids)
      const;
  llvm::json::Object WorkspaceDiagnosticReportForPath(
      const std::filesystem::path& path,
      const std::unordered_map<std::string, std::string>& previous_result_ids,
      DiagnosticTextCache* text_cache) const;
  llvm::json::Array ReferenceLocationsForSymbol(
      const analysis::LanguageSymbolInfo& symbol,
      bool include_declaration) const;

  // Threading model: all JSON-RPC messages are read and handled synchronously
  // on the Run() thread; the only other thread is the analysis worker. State
  // touched solely by request handling (documents_, the semantic-token result
  // caches) is therefore unsynchronized by design. State shared with the worker
  // (projects_by_root_ via state_mutex_, the pending/generation bookkeeping via
  // analysis_mutex_) is mutex-guarded, and all socket writes go through
  // output_mutex_. Moving request handling off the Run() thread would require
  // revisiting these invariants.
  LspServerOptions server_options_;
  std::ofstream log_;
  StdioJsonRpc rpc_;
  tooling::DocumentStore documents_;
  std::vector<std::filesystem::path> workspace_roots_;
  std::unordered_map<std::string, std::shared_ptr<const ProjectSnapshot>>
      projects_by_root_;
  mutable std::mutex state_mutex_;
  std::mutex output_mutex_;
  std::mutex analysis_mutex_;
  std::condition_variable analysis_cv_;
  std::deque<PendingAnalysis> pending_analyses_;
  std::unordered_map<std::string, std::uint64_t> analysis_generations_;
  std::unordered_map<std::string, std::vector<std::int64_t>>
      semantic_token_data_by_result_id_;
  std::deque<std::string> semantic_token_result_id_order_;
  std::thread analysis_worker_;
  bool analysis_worker_stop_ = false;
  bool initialize_completed_ = false;
  bool shutdown_requested_ = false;
  bool running_ = true;
  bool declaration_link_support_ = false;
  bool definition_link_support_ = false;
  bool implementation_link_support_ = false;
  bool type_definition_link_support_ = false;
  bool hierarchical_document_symbol_support_ = false;
  bool workspace_edit_document_changes_support_ = false;
  bool completion_snippet_support_ = false;
  bool watched_files_dynamic_registration_ = false;
  bool workspace_configuration_supported_ = false;
  bool semantic_token_refresh_supported_ = false;
  bool inlay_hint_refresh_supported_ = false;
  bool code_lens_refresh_supported_ = false;
  bool diagnostic_refresh_supported_ = false;
  TraceMode trace_mode_ = TraceMode::Off;
  std::optional<std::string> pending_workspace_configuration_request_id_;
  std::uint64_t next_server_request_id_ = 1;
};

}  // namespace ultraviolet::lsp
