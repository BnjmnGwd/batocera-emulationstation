#include "guis/GuiBatEq.h"

#include "guis/GuiSettings.h"
#include "components/OptionListComponent.h"
#include "components/SliderComponent.h"
#include "components/SwitchComponent.h"
#include "components/TextComponent.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "LocaleES.h"
#include "Log.h"
#include "Settings.h"
#include "ThemeData.h"
#include "Window.h"

#include <rapidjson/document.h>
#include <sys/wait.h>
#include <cstdio>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>

#define BATEQ_DEFAULT_COMMAND "/userdata/system/bateq/bateq"
#define BATEQ_TIMEOUT_SECONDS 5
#define BATEQ_SEND_INTERVAL_MS 250

namespace
{
	struct BatEqStatus
	{
		bool running = false;
		std::string profile;
		std::vector<std::string> profiles;
		float bass = 0;
		float treble = 0;
		bool delayEnabled = false;
		float maxBoost = 6;
		float maxCut = 12;
	};

	struct BatEqResult
	{
		int exitCode = -1;
		std::string message;		// the error, when it failed
		BatEqStatus status;			// when it answered with one
		bool hasStatus = false;
	};

	// The range the sliders are built with : the limits of the last status, since a slider can't change its range
	static std::atomic<float> sMaxBoost(6.0f);
	static std::atomic<float> sMaxCut(12.0f);

	static std::string getCommand()
	{
		std::string command = Settings::getInstance()->getString("espro.bateq.command");
		return command.empty() ? BATEQ_DEFAULT_COMMAND : command;
	}

	static std::string quote(const std::string& value)
	{
		std::string ret = "'";
		for (char c : value)
		{
			if (c == '\'')
				ret += "'\\''";
			else
				ret += c;
		}
		return ret + "'";
	}

	static float readFloat(const rapidjson::Value& obj, const char* name, float def)
	{
		if (obj.IsObject() && obj.HasMember(name) && obj[name].IsNumber())
			return (float) obj[name].GetDouble();

		return def;
	}

	static bool parseStatus(const rapidjson::Value& obj, BatEqStatus& status)
	{
		if (!obj.IsObject() || !obj.HasMember("bass_db"))
			return false;

		status.running = obj.HasMember("running") && obj["running"].IsBool() ? obj["running"].GetBool() : true;
		status.profile = obj.HasMember("profile") && obj["profile"].IsString() ? obj["profile"].GetString() : "";
		status.bass = readFloat(obj, "bass_db", 0);
		status.treble = readFloat(obj, "treble_db", 0);
		status.delayEnabled = obj.HasMember("delay_enabled") && obj["delay_enabled"].IsBool() && obj["delay_enabled"].GetBool();

		status.profiles.clear();
		if (obj.HasMember("profiles") && obj["profiles"].IsArray())
			for (auto& p : obj["profiles"].GetArray())
				if (p.IsString())
					status.profiles.push_back(p.GetString());

		if (obj.HasMember("limits") && obj["limits"].IsObject())
		{
			status.maxBoost = readFloat(obj["limits"], "max_boost_db", status.maxBoost);
			status.maxCut = readFloat(obj["limits"], "max_cut_db", status.maxCut);
		}

		return true;
	}

	// Runs a shell command : its output, and its exit code ( -1 when it can't start )
	static int runShell(const std::string& line, std::string& output)
	{
		FILE* pipe = popen(line.c_str(), "r");
		if (pipe == nullptr)
			return -1;

		char buffer[1024];
		size_t count;
		while ((count = fread(buffer, 1, sizeof(buffer), pipe)) > 0)
			output.append(buffer, count);

		int status = pclose(pipe);
		return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
	}

	// Runs `bateq <args> --json` ( or any command with a "--json" answer ). Blocks : only for worker threads
	static BatEqResult runBatEq(const std::string& command, const std::string& args)
	{
		BatEqResult ret;

		std::string line = "timeout " + std::to_string(BATEQ_TIMEOUT_SECONDS) + " " + quote(command) + " " + args + " --json 2>/dev/null";

		std::string output;
		ret.exitCode = runShell(line, output);

		rapidjson::Document doc;
		bool parsed = !doc.Parse(output.c_str()).HasParseError() && doc.IsObject();

		if (ret.exitCode == 0)
		{
			if (parsed)
				ret.hasStatus = parseStatus(doc, ret.status);
			return ret;
		}

		if (parsed && doc.HasMember("error") && doc["error"].IsObject() && doc["error"].HasMember("message") && doc["error"]["message"].IsString())
			ret.message = doc["error"]["message"].GetString();
		else if (ret.exitCode == 124)
			ret.message = _("BATEQ DID NOT ANSWER");
		else if (ret.exitCode == 4)
			ret.message = _("BATEQ IS NOT RUNNING");
		else
			ret.message = _("BATEQ FAILED") + " (" + std::to_string(ret.exitCode) + ")";

		return ret;
	}

	static std::string toValue(const std::string& name)
	{
		return Utils::String::toLower(name);
	}

	static std::string dbText(float value)
	{
		char buffer[32];
		snprintf(buffer, sizeof(buffer), "%.1f", value);
		return buffer;
	}

	// The last slider values still waiting to go out. Shared with the sender thread
	struct Pending
	{
		std::mutex lock;
		bool hasBass = false;
		bool hasTreble = false;
		float bass = 0;
		float treble = 0;
		bool sending = false;
	};

	// The screen's state. Lives while the screen does : worker threads only hold a weak pointer and
	// hand their results to the UI thread, which drops them when the screen is gone
	class BatEqPanel : public std::enable_shared_from_this<BatEqPanel>
	{
	public:
		BatEqPanel(Window* window, const std::string& command) : mWindow(window), mCommand(command), mPending(std::make_shared<Pending>()) {}

		void build(GuiSettings* gui);
		void refresh();

	private:
		enum Availability { LOADING, RUNNING, NOT_RUNNING, NOT_INSTALLED };

		void setAvailability(Availability state);
		void showStatus(const BatEqStatus& status, bool sliders);
		void request(const std::string& args);
		void queueSlider(bool bass, float value);
		void sendPending();
		void startService();
		void fail(const std::string& message);
		bool isUsable();

		Window* mWindow;
		std::string mCommand;
		std::shared_ptr<Pending> mPending;

		std::shared_ptr<TextComponent> mStatusText;
		std::shared_ptr<OptionListComponent<std::string>> mPreset;
		std::shared_ptr<SliderComponent> mBass;
		std::shared_ptr<SliderComponent> mTreble;
		std::shared_ptr<SwitchComponent> mDelay;

		Availability mState = LOADING;
		bool mUpdating = false;
		int mSerial = 0;				// the newest request : older answers are ignored
		float mShownBass = 0;
		float mShownTreble = 0;
		bool mShownDelay = false;
		std::string mShownPreset;
		std::chrono::steady_clock::time_point mLastNotice;
	};

	void BatEqPanel::build(GuiSettings* gui)
	{
		auto theme = ThemeData::getMenuTheme();

		mStatusText = std::make_shared<TextComponent>(mWindow, _("LOADING"), theme->Text.font, theme->Text.color);
		gui->addWithLabel(_("STATUS"), mStatusText);

		std::vector<std::pair<std::string, std::string>> presets;
		for (auto name : { "low", "medium", "high", "night", "custom" })
			presets.push_back(std::make_pair(Utils::String::toUpper(name), std::string(name)));

		mPreset = std::make_shared<OptionListComponent<std::string>>(mWindow, _("PRESET"), false);
		mPreset->addRange(presets, "medium");
		gui->addWithLabel(_("PRESET"), mPreset);

		float cut = sMaxCut.load();
		float boost = sMaxBoost.load();

		mBass = std::make_shared<SliderComponent>(mWindow, -cut, boost, 0.5f, " dB");
		mBass->setValue(0);
		gui->addWithLabel(_("BASS"), mBass);

		mTreble = std::make_shared<SliderComponent>(mWindow, -cut, boost, 0.5f, " dB");
		mTreble->setValue(0);
		gui->addWithLabel(_("TREBLE"), mTreble);

		mDelay = std::make_shared<SwitchComponent>(mWindow);
		gui->addWithLabel(_("DELAY (150 MS)"), mDelay);

		// The callbacks hold the panel weakly : the screen owns it ( through a save function ), not the other way round
		std::weak_ptr<BatEqPanel> weak = shared_from_this();

		gui->addEntry(_("START THE EQUALISER"), false, [weak]
		{
			auto self = weak.lock();
			if (self != nullptr)
				self->startService();
		});

		mPreset->setSelectedChangedCallback([weak](const std::string& name)
		{
			auto self = weak.lock();
			if (self == nullptr || self->mUpdating)
				return;

			if (!self->isUsable())
			{
				self->mUpdating = true;
				self->mPreset->setSelectedValue(self->mShownPreset);
				self->mUpdating = false;
				return;
			}

			if (name == self->mShownPreset)
				return;

			self->request("preset " + name);
		});

		mBass->setOnValueChanged([weak](const float& value)
		{
			auto self = weak.lock();
			if (self != nullptr && !self->mUpdating)
				self->queueSlider(true, value);
		});

		mTreble->setOnValueChanged([weak](const float& value)
		{
			auto self = weak.lock();
			if (self != nullptr && !self->mUpdating)
				self->queueSlider(false, value);
		});

		mDelay->setOnChangedCallback([weak]
		{
			auto self = weak.lock();
			if (self == nullptr || self->mUpdating)
				return;

			if (!self->isUsable())
			{
				self->mUpdating = true;
				self->mDelay->setState(self->mShownDelay);
				self->mUpdating = false;
				return;
			}

			self->request(self->mDelay->getState() ? "delay on" : "delay off");
		});

		refresh();
	}

	bool BatEqPanel::isUsable()
	{
		if (mState == RUNNING)
			return true;

		// not once per click of a slider's repeat
		auto now = std::chrono::steady_clock::now();
		if (now - mLastNotice > std::chrono::seconds(2))
		{
			mLastNotice = now;
			mWindow->displayNotificationMessage(mState == NOT_INSTALLED ? _("BATEQ IS NOT INSTALLED") : mState == LOADING ? _("BATEQ IS LOADING") : _("BATEQ IS NOT RUNNING"));
		}

		return false;
	}

	void BatEqPanel::setAvailability(Availability state)
	{
		mState = state;

		switch (state)
		{
		case LOADING: mStatusText->setText(_("LOADING")); break;
		case RUNNING: mStatusText->setText(_("RUNNING")); break;
		case NOT_RUNNING: mStatusText->setText(_("NOT RUNNING")); break;
		case NOT_INSTALLED: mStatusText->setText(_("NOT INSTALLED")); break;
		}

		// grey the controls out unless the equaliser answers
		unsigned char opacity = (state == RUNNING) ? 255 : 90;
		mPreset->setOpacity(opacity);
		mBass->setOpacity(opacity);
		mTreble->setOpacity(opacity);
		mDelay->setOpacity(opacity);
	}

	// Puts the equaliser's values on the controls, without sending them back
	void BatEqPanel::showStatus(const BatEqStatus& status, bool sliders)
	{
		sMaxBoost = status.maxBoost;
		sMaxCut = status.maxCut;

		mUpdating = true;

		// profiles the screen doesn't know yet
		for (auto name : status.profiles)
			mPreset->add(Utils::String::toUpper(name), name, false);

		if (!status.profile.empty() && mPreset->setSelectedValue(status.profile))
			mShownPreset = status.profile;

		if (sliders)
		{
			mBass->setValue(status.bass);
			mTreble->setValue(status.treble);
			mShownBass = status.bass;
			mShownTreble = status.treble;
			mDelay->setState(status.delayEnabled);
			mShownDelay = status.delayEnabled;
		}

		mUpdating = false;
		setAvailability(status.running ? RUNNING : NOT_RUNNING);
	}

	void BatEqPanel::fail(const std::string& message)
	{
		mWindow->displayNotificationMessage(message);
		refresh();	// the controls go back to the real values
	}

	// Reads the status and the presets, on a worker thread
	void BatEqPanel::refresh()
	{
		if (!Utils::FileSystem::exists(mCommand))
		{
			setAvailability(NOT_INSTALLED);
			return;
		}

		int serial = ++mSerial;

		std::weak_ptr<BatEqPanel> weak = shared_from_this();
		Window* window = mWindow;
		std::string command = mCommand;

		std::thread([weak, window, command, serial]
		{
			BatEqResult status = runBatEq(command, "status");
			BatEqResult presets;
			if (status.exitCode == 0)
				presets = runBatEq(command, "presets");

			window->postToUiThread([weak, status, presets, serial]
			{
				auto self = weak.lock();
				if (self == nullptr || serial != self->mSerial)
					return;

				if (status.exitCode == 4)
					self->setAvailability(NOT_RUNNING);
				else if (status.exitCode != 0 || !status.hasStatus)
				{
					self->setAvailability(NOT_RUNNING);
					self->mWindow->displayNotificationMessage(status.message.empty() ? _("BATEQ DID NOT ANSWER") : status.message);
				}
				else
					self->showStatus(status.status, true);
			});
		}).detach();
	}

	// preset / delay : applied at once. The answer is the new status
	void BatEqPanel::request(const std::string& args)
	{
		int serial = ++mSerial;

		std::weak_ptr<BatEqPanel> weak = shared_from_this();
		Window* window = mWindow;
		std::string command = mCommand;

		std::thread([weak, window, command, args, serial]
		{
			BatEqResult result = runBatEq(command, args);

			window->postToUiThread([weak, result, serial]
			{
				auto self = weak.lock();
				if (self == nullptr || serial != self->mSerial)	// a newer request went out : this answer is old
					return;

				if (result.exitCode != 0 || !result.hasStatus)
				{
					self->fail(result.message.empty() ? _("BATEQ DID NOT ANSWER") : result.message);
					return;
				}

				self->showStatus(result.status, true);
			});
		}).detach();
	}

	void BatEqPanel::queueSlider(bool bass, float value)
	{
		if (!isUsable())
		{
			// back to the real value
			mUpdating = true;
			(bass ? mBass : mTreble)->setValue(bass ? mShownBass : mShownTreble);
			mUpdating = false;
			return;
		}

		{
			std::lock_guard<std::mutex> lock(mPending->lock);
			if (bass)
			{
				mPending->hasBass = true;
				mPending->bass = value;
			}
			else
			{
				mPending->hasTreble = true;
				mPending->treble = value;
			}

			if (mPending->sending)
				return;

			mPending->sending = true;
		}

		sendPending();
	}

	// One sender at a time : the first change goes out at once, then at most one call every 250 ms, always ending with the last value
	void BatEqPanel::sendPending()
	{
		std::weak_ptr<BatEqPanel> weak = shared_from_this();
		Window* window = mWindow;
		std::string command = mCommand;
		auto pending = mPending;

		std::thread([weak, window, command, pending]
		{
			while (true)
			{
				std::string args;
				{
					std::lock_guard<std::mutex> lock(pending->lock);
					if (pending->hasBass)
					{
						args = "set bass " + dbText(pending->bass);
						pending->hasBass = false;
					}
					else if (pending->hasTreble)
					{
						args = "set treble " + dbText(pending->treble);
						pending->hasTreble = false;
					}
					else
					{
						pending->sending = false;
						return;
					}
				}

				BatEqResult result = runBatEq(command, args);

				bool more;
				{
					std::lock_guard<std::mutex> lock(pending->lock);
					more = pending->hasBass || pending->hasTreble;
				}

				window->postToUiThread([weak, result, more]
				{
					auto self = weak.lock();
					if (self == nullptr)
						return;

					if (result.exitCode != 0 || !result.hasStatus)
					{
						self->fail(result.message.empty() ? _("BATEQ DID NOT ANSWER") : result.message);
						return;
					}

					// the sliders are the user's while they move : only the preset name ( "custom" ) follows
					if (!more)
					{
						self->showStatus(result.status, false);
						self->mShownBass = result.status.bass;
						self->mShownTreble = result.status.treble;
					}
				});

				std::this_thread::sleep_for(std::chrono::milliseconds(BATEQ_SEND_INTERVAL_MS));
			}
		}).detach();
	}

	void BatEqPanel::startService()
	{
		if (!Utils::FileSystem::exists(mCommand))
		{
			setAvailability(NOT_INSTALLED);
			mWindow->displayNotificationMessage(_("BATEQ IS NOT INSTALLED"));
			return;
		}

		if (mState == RUNNING)
		{
			mWindow->displayNotificationMessage(_("BATEQ IS ALREADY RUNNING"));
			return;
		}

		setAvailability(LOADING);
		++mSerial;

		std::weak_ptr<BatEqPanel> weak = shared_from_this();
		Window* window = mWindow;

		std::thread([weak, window]
		{
			std::string ignored;
			runShell("timeout 20 batocera-services start bateq >/dev/null 2>&1", ignored);

			window->postToUiThread([weak]
			{
				auto self = weak.lock();
				if (self != nullptr)
					self->refresh();
			});
		}).detach();
	}
}

// The panel lives as long as the screen : the screen keeps it in a save function ( run when the screen closes, harmless )
void GuiBatEq::addGroup(Window* window, GuiSettings* gui, bool withHeader)
{
	auto panel = std::make_shared<BatEqPanel>(window, getCommand());

	if (withHeader)
		gui->addGroup(_("EQUALISER"));

	panel->build(gui);
	gui->addSaveFunc([panel] { });
}

void GuiBatEq::show(Window* window)
{
	auto s = new GuiSettings(window, _("EQUALISER").c_str());
	addGroup(window, s, false);
	window->pushGui(s);
}
