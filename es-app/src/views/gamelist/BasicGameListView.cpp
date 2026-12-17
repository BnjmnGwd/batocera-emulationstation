#include "TimeOfDay.h"
#include "views/gamelist/BasicGameListView.h"

#include "utils/FileSystemUtil.h"
#include "views/UIModeController.h"
#include "views/ViewController.h"
#include "CollectionSystemManager.h"
#include "Settings.h"
#include "SystemData.h"
#include "SystemConf.h"
#include "FileData.h"
#include "LocaleES.h"
#include "GameNameFormatter.h"
#include "TextToSpeech.h"
#include "utils/TimeUtil.h"

BasicGameListView::BasicGameListView(Window* window, FolderData* root)
	: ISimpleGameListView(window, root), mList(window)
{
	mList.longMouseClick += this;

	mList.setSize(mSize.x(), mSize.y() * 0.8f);
	mList.setPosition(0, mSize.y() * 0.2f);
	mList.setDefaultZIndex(20);

	// the theme may ask for a short text at the right end of each row (<rightText>releasedate</rightText>)
	mList.setRightTextProvider([](FileData* const& file, const std::string& field, const std::string& format) -> std::string
		{
			if (file == nullptr || file->getType() != GAME || field != "releasedate")
				return "";

			auto date = file->getMetadata(MetaDataId::ReleaseDate);
			if (date.empty())
				return "";

			auto time = Utils::Time::stringToTime(date, "%Y%m%dT%H%M%S");
			if (time <= 0)
				return "";

			return Utils::Time::timeToString(time, format.empty() ? "%d/%m/%Y" : format);
		});

	mList.setCursorChangedCallback([&](const CursorState& /*state*/) 
		{
		updateThemeExtrasBindings();
		  FileData* file = (mList.size() == 0 || mList.isScrolling()) ? NULL : mList.getSelected();
		  if (file != nullptr)
		    file->setSelectedGame();
		  
			if (mRoot->getSystem()->isCollection())
				updateHelpPrompts();
		});

	addChild(&mList);

	populateList(root->getChildrenListToDisplay());
}

void BasicGameListView::onThemeChanged(const std::shared_ptr<ThemeData>& theme)
{
	ISimpleGameListView::onThemeChanged(theme);
	using namespace ThemeFlags;
	mList.applyTheme(theme, getName(), "gamelist", ALL);
	onSceneChanged();

	sortChildren();
}

// A theme may give the list other colours per time-of-day scene : <view name="detailed_day"><textlist name="gamelist"> (pale glass needs dark ink)
void BasicGameListView::onSceneChanged()
{
	if (mTheme == nullptr)
		return;

	// a custom view (library ...) takes the ink of the view it is built on
	std::string viewName = getName();
	std::string baseType = mTheme->getCustomViewBaseType(viewName);
	if (!baseType.empty())
		viewName = baseType;

	mList.applyColors(mTheme, viewName + "_" + TimeOfDay::current(), "gamelist");
}

void BasicGameListView::onFileChanged(FileData* file, FileChangeType change)
{
	if(change == FILE_METADATA_CHANGED)
	{
		// might switch to a detailed view
		ViewController::get()->reloadGameListView(this);
		return;
	}

	ISimpleGameListView::onFileChanged(file, change);
}

void BasicGameListView::populateList(const std::vector<FileData*>& files)
{
	updateHeaderLogoAndText();

	mList.clear();

	if (files.size() > 0)
	{
		bool showParentFolder = mRoot->getSystem()->getShowParentFolder();
		if (showParentFolder && mCursorStack.size())
			mList.add(". .", createParentFolderData(), true);

		GameNameFormatter formatter(mRoot->getSystem());

		for (auto file : files)		
			mList.add(formatter.getDisplayName(file), file, file->getType() == FOLDER);

		// if we have the ".." PLACEHOLDER, then select the first game instead of the placeholder
		if (showParentFolder && mCursorStack.size() && mList.size() > 1 && mList.getCursorIndex() == 0)
			mList.setCursorIndex(1);
	}
	else
	{
		addPlaceholder();
	}

	updateFolderPath();

	if (mShowing)
		onShow();
}

FileData* BasicGameListView::getCursor()
{
	if (mList.size() == 0)
		return nullptr;

	return mList.getSelected();
}

std::shared_ptr<std::vector<FileData*>> recurseFind(FileData* toFind, FolderData* folder, std::stack<FileData*>& stack)
{
	auto items = folder->getChildrenListToDisplay();

	for (auto item : items)
		if (toFind == item)
			return std::make_shared<std::vector<FileData*>>(items);

	for (auto item : items)
	{
		if (item->getType() == FOLDER)
		{
			stack.push(item);

			auto ret = recurseFind(toFind, (FolderData*)item, stack);
			if (ret != nullptr)
				return ret;

			stack.pop();
		}
	}

	if (stack.empty())
		return std::make_shared<std::vector<FileData*>>(items);

	return nullptr;
}

void BasicGameListView::resetLastCursor()
{
	mList.resetLastCursor();
}

void BasicGameListView::setCursor(FileData* cursor)
{
	if (cursor && !mList.setCursor(cursor) && !cursor->isPlaceHolder())
	{
		std::stack<FileData*> stack;
		auto childrenToDisplay = mRoot->findChildrenListToDisplayAtCursor(cursor, stack);
		if (childrenToDisplay != nullptr)
		{
			mCursorStack = stack;
			populateList(*childrenToDisplay.get());
			mList.setCursor(cursor);
			TextToSpeech::getInstance()->say(cursor->getName());
		}
	}
}

void BasicGameListView::addPlaceholder()
{
	// empty list - add a placeholder
	FileData* placeholder = createNoEntriesPlaceholder();
	mList.add(placeholder->getName(), placeholder, true);
}

std::string BasicGameListView::getQuickSystemSelectRightButton()
{
	return "right";
}

std::string BasicGameListView::getQuickSystemSelectLeftButton()
{
	return "left";
}

void BasicGameListView::launch(FileData* game)
{
	ViewController::get()->launch(game);
}

void BasicGameListView::remove(FileData *game)
{
	mList.remove(game);

	mRoot->removeFromVirtualFolders(game);
	delete game;                                 // remove before repopulating (removes from parent)

	if (mList.size() == 0)
		addPlaceholder();

	ViewController::get()->reloadGameListView(this);
}

void BasicGameListView::setCursorIndex(int cursor)
{
	mList.setCursorIndex(cursor);
}

int BasicGameListView::getCursorIndex()
{
	return mList.getCursorIndex();
}

std::vector<FileData*> BasicGameListView::getFileDataEntries()
{
	return mList.getObjects();	
}


void BasicGameListView::onLongMouseClick(GuiComponent* component)
{
	if (component != &mList)
		return;

	if (Settings::getInstance()->getBool("GameOptionsAtNorth"))
		showSelectedGameSaveSnapshots();
	else
		showSelectedGameOptions();
}

bool BasicGameListView::onMouseWheel(int delta)
{
	return mList.onMouseWheel(delta);
}

void BasicGameListView::onShow()
{
	ISimpleGameListView::onShow();

	if (typeid(*this) == typeid(BasicGameListView))
	{
		FileData* selectedGame = getCursor();
		if (selectedGame != nullptr)
			selectedGame->setSelectedGame();
	}
}