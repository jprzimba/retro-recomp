#pragma once
#include "launcher/settings.h"
#include "common/platform_id.h"
#include "core/megadrive/rom.h"
#include "core/megadrive/recompiler/recompiler.h"
#include "core/snes/recompiler/recompiler.h"
#include "core/snes/rom.h"
#include "core/psx/disc.h"
#include "core/mastersystem/rom.h"
#include <windows.h>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace RetroRecomp {

	class LauncherWindow {
	public:
		bool create(HINSTANCE instance, int showCommand);
		HWND hwnd() const {
			return hwnd_;
		}
		Settings &settings() {
			return settings_;
		}
		const Settings &settings() const {
			return settings_;
		}

	private:
		static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
		LRESULT handle(UINT, WPARAM, LPARAM);

		enum class Tab { Play,
			             Settings };
		enum class CaptureKind { None,
			                     Keyboard,
			                     Xbox,
			                     Sony };

		struct QueueItem {
			std::string path;
			std::string fileName;
			std::string status; // Queued / Converting / Done / Failed
		};

		void createControls();
		void layout();
		void loadRom(const std::string &path);
		void loadPsxDiscAsync(const std::string &path, const std::string &detail);
		void finishPsxDiscLoad(bool ok, const std::string &path, const std::string &detail, const RetroRecomp::psx::PsxDisc &disc, const std::string &error);
		void setTaskProgress(int percent, const std::string &status);
		void browseRom();
		void startRecompile();
		void refreshQueueList();
		int firstQueuedIndex() const;
		bool startNextInQueue();
		void beginConvertCurrent();
		void removeSelectedFromQueue();
		void clearQueue();
		void startGame();
		void clearCache();
		void switchTab(Tab tab);
		void commitSettings();
		void appendLog(const std::string &line);
		void updateRomInfo();
		void updateButtons();
		void setStatus(const std::string &text);
		void paintChrome(HDC dc);
		void paintSettings(HDC dc);
		std::wstring rowValueText(int rowIndex) const;
		void drawTabButton(const DRAWITEMSTRUCT* dis, int tabIndex);
		void settingsKeyInput(WPARAM vk);
		void settingsAdjustSelected(int delta);
		void settingsSelectRelative(int delta);
		void startCapture(CaptureKind kind);
		void finishCapture(bool cancelled);
		void pollCapturePads();
		bool sfa2PatchesAvailable() const;

		HINSTANCE instance_ = nullptr;
		HWND hwnd_ = nullptr;
		Settings settings_;
		Rom rom_;
		// Console of the loaded ROM (see common/platform_id.h). SNES images use
		// the separate SNES pipeline, cache (snes_cache/*.snc) and ReleaseSNES/.
		RomPlatformInfo platformInfo_;
		RetroRecomp::snes::SnesRom snesRom_;
		RetroRecomp::psx::PsxDisc psxDisc_;
		RetroRecomp::mastersystem::SmsRom smsRom_;
		bool romLoaded_ = false;
		bool compiled_ = false;
		bool loading_ = false;
		bool pendingConvertAfterLoad_ = false;
		bool working_ = false;
		bool gameRunning_ = false;
		RecompileReport report_;
		RetroRecomp::snes::SnesRecompileReport snesReport_;
		std::thread worker_;
		std::thread loadWorker_;
		std::atomic<bool> closing_ { false };
		HANDLE gameThread_ = nullptr;

		Tab activeTab_ = Tab::Play;
		int settingsCategory_ = 0; // 0 Video, 1 Audio, 2 Controls
		int settingsRow_ = 0; // index into the current category's row list
		int settingsScroll_ = 0; // first visible row index
		int hoverRow_ = -1;
		CaptureKind captureKind_ = CaptureKind::None;
		int captureAction_ = -1; // PadAction being captured
		int capturePlayer_ = 0; // player (0/1) the captured binding belongs to
		bool captureSnes_ = false; // captured binding is an SNES binding
		bool capturePsx_ = false; // captured binding is a PlayStation binding
		bool captureSms_ = false; // captured binding is a Master System binding
		u16 captureBaselineX_ = 0;
		u32 captureBaselineSony_ = 0;

		HWND title_ = nullptr;
		HWND subtitle_ = nullptr;
		HWND romLabel_ = nullptr;
		HWND romEdit_ = nullptr;
		HWND browse_ = nullptr;
		HWND info_ = nullptr;
		HWND queueList_ = nullptr;
		HWND queueRemove_ = nullptr;
		HWND queueClear_ = nullptr;
		std::vector<QueueItem> queue_;
		int convertingIndex_ = -1;
		int queueDoneCount_ = 0;
		int queueFailedCount_ = 0;
		HWND recompile_ = nullptr;
		HWND start_ = nullptr;
		HWND settingsButton_ = nullptr;
		HWND clearCache_ = nullptr;
		HWND progress_ = nullptr;
		HWND status_ = nullptr;
		HWND logEdit_ = nullptr;
		HWND playTab_ = nullptr;
		HWND settingsTab_ = nullptr;

		HFONT titleFont_ = nullptr;
		HFONT subtitleFont_ = nullptr;
		HFONT bodyFont_ = nullptr;
		HFONT logFont_ = nullptr;
		HFONT tabFont_ = nullptr;
		HBRUSH backgroundBrush_ = nullptr;
		HBRUSH panelBrush_ = nullptr;
		HBRUSH editBrush_ = nullptr;
		std::string statusText_;
		std::string infoText_; // ROM info lines, drawn owner-side in paintChrome
	};

} // namespace RetroRecomp
