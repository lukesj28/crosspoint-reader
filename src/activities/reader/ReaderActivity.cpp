#include "ReaderActivity.h"

#include <HalStorage.h>

#include "Epub.h"
#include "EpubReaderActivity.h"
#include "Txt.h"
#include "TxtReaderActivity.h"
#include "Xtc.h"
#include "XtcReaderActivity.h"
#include "activities/util/FullScreenMessageActivity.h"
#include "util/StringUtils.h"

#include <algorithm>
#include <vector>

#include "CrossPointState.h"

std::string ReaderActivity::extractFolderPath(const std::string& filePath) {
  const auto lastSlash = filePath.find_last_of('/');
  if (lastSlash == std::string::npos || lastSlash == 0) {
    return "/";
  }
  return filePath.substr(0, lastSlash);
}

bool ReaderActivity::isXtcFile(const std::string& path) {
  return StringUtils::checkFileExtension(path, ".xtc") || StringUtils::checkFileExtension(path, ".xtch");
}

bool ReaderActivity::isTxtFile(const std::string& path) {
  return StringUtils::checkFileExtension(path, ".txt") ||
         StringUtils::checkFileExtension(path, ".md");  // Treat .md as txt files (until we have a markdown reader)
}

std::unique_ptr<Epub> ReaderActivity::loadEpub(const std::string& path) {
  if (!Storage.exists(path.c_str())) {
    Serial.printf("[%lu] [   ] File does not exist: %s\n", millis(), path.c_str());
    return nullptr;
  }

  auto epub = std::unique_ptr<Epub>(new Epub(path, "/.crosspoint"));
  if (epub->load()) {
    return epub;
  }

  Serial.printf("[%lu] [   ] Failed to load epub\n", millis());
  return nullptr;
}

std::unique_ptr<Xtc> ReaderActivity::loadXtc(const std::string& path) {
  if (!Storage.exists(path.c_str())) {
    Serial.printf("[%lu] [   ] File does not exist: %s\n", millis(), path.c_str());
    return nullptr;
  }

  auto xtc = std::unique_ptr<Xtc>(new Xtc(path, "/.crosspoint"));
  if (xtc->load()) {
    return xtc;
  }

  Serial.printf("[%lu] [   ] Failed to load XTC\n", millis());
  return nullptr;
}

std::unique_ptr<Txt> ReaderActivity::loadTxt(const std::string& path) {
  if (!Storage.exists(path.c_str())) {
    Serial.printf("[%lu] [   ] File does not exist: %s\n", millis(), path.c_str());
    return nullptr;
  }

  auto txt = std::unique_ptr<Txt>(new Txt(path, "/.crosspoint"));
  if (txt->load()) {
    return txt;
  }

  Serial.printf("[%lu] [   ] Failed to load TXT\n", millis());
  return nullptr;
}

void ReaderActivity::goToLibrary(const std::string& fromBookPath) {
  // If coming from a book, start in that book's folder; otherwise start from root
  const auto initialPath = fromBookPath.empty() ? "/" : extractFolderPath(fromBookPath);
  onGoToLibrary(initialPath);
}

void ReaderActivity::onGoToEpubReader(std::unique_ptr<Epub> epub) {
  const auto epubPath = epub->getPath();
  currentBookPath = epubPath;
  exitActivity();
  enterNewActivity(new EpubReaderActivity(
      renderer, mappedInput, std::move(epub), [this, epubPath] { goToLibrary(epubPath); }, [this] { onGoBack(); }));
}

void ReaderActivity::onGoToXtcReader(std::unique_ptr<Xtc> xtc) {
  const auto xtcPath = xtc->getPath();
  currentBookPath = xtcPath;
  exitActivity();
  enterNewActivity(new XtcReaderActivity(
      renderer, mappedInput, std::move(xtc), [this, xtcPath] { goToLibrary(xtcPath); }, [this] { onGoBack(); }));
}

void ReaderActivity::onGoToTxtReader(std::unique_ptr<Txt> txt) {
  const auto txtPath = txt->getPath();
  currentBookPath = txtPath;
  exitActivity();
  enterNewActivity(new TxtReaderActivity(
      renderer, mappedInput, std::move(txt), [this, txtPath] { goToLibrary(txtPath); }, [this] { onGoBack(); }));
}

std::string ReaderActivity::findMangaChapter(const std::string& seriesDir) {
  // If last opened book belongs to this series, resume it
  if (!APP_STATE.openEpubPath.empty() &&
      APP_STATE.openEpubPath.find(seriesDir + "/") == 0) {
    if (Storage.exists(APP_STATE.openEpubPath.c_str())) {
      return APP_STATE.openEpubPath;
    }
  }

  // Otherwise find first chapter directory with main_*.xtc
  auto root = Storage.open(seriesDir.c_str());
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    return "";
  }

  std::vector<std::string> dirs;
  char name[256];
  root.rewindDirectory();
  for (auto entry = root.openNextFile(); entry; entry = root.openNextFile()) {
    entry.getName(name, sizeof(name));
    if (entry.isDirectory() && name[0] != '.') {
      dirs.emplace_back(name);
    }
    entry.close();
  }
  root.close();

  std::sort(dirs.begin(), dirs.end());

  for (const auto& dir : dirs) {
    std::string dirPath = seriesDir + "/" + dir;
    auto chapterRoot = Storage.open(dirPath.c_str());
    if (!chapterRoot || !chapterRoot.isDirectory()) {
      if (chapterRoot) chapterRoot.close();
      continue;
    }
    char entryName[256];
    chapterRoot.rewindDirectory();
    for (auto entry = chapterRoot.openNextFile(); entry; entry = chapterRoot.openNextFile()) {
      entry.getName(entryName, sizeof(entryName));
      std::string fname(entryName);
      if (fname.find("main_") == 0 && fname.size() > 4 &&
          fname.substr(fname.size() - 4) == ".xtc") {
        entry.close();
        chapterRoot.close();
        return dirPath + "/" + fname;
      }
      entry.close();
    }
    chapterRoot.close();
  }

  return "";
}

void ReaderActivity::onEnter() {
  ActivityWithSubactivity::onEnter();

  if (initialBookPath.empty()) {
    goToLibrary();  // Start from root when entering via Browse
    return;
  }

  currentBookPath = initialBookPath;

  // Check if path is a manga series folder (not a file)
  if (!initialBookPath.empty() && !isXtcFile(initialBookPath) && !isTxtFile(initialBookPath) &&
      !StringUtils::checkFileExtension(initialBookPath, ".epub")) {
    auto root = Storage.open(initialBookPath.c_str());
    if (root && root.isDirectory()) {
      root.close();
      std::string chapterPath = findMangaChapter(initialBookPath);
      if (!chapterPath.empty()) {
        auto xtc = loadXtc(chapterPath);
        if (xtc) {
          onGoToXtcReader(std::move(xtc));
          return;
        }
      }
      onGoBack();
      return;
    }
    if (root) root.close();
  }

  if (isXtcFile(initialBookPath)) {
    auto xtc = loadXtc(initialBookPath);
    if (!xtc) {
      onGoBack();
      return;
    }
    onGoToXtcReader(std::move(xtc));
  } else if (isTxtFile(initialBookPath)) {
    auto txt = loadTxt(initialBookPath);
    if (!txt) {
      onGoBack();
      return;
    }
    onGoToTxtReader(std::move(txt));
  } else {
    auto epub = loadEpub(initialBookPath);
    if (!epub) {
      onGoBack();
      return;
    }
    onGoToEpubReader(std::move(epub));
  }
}
