// A loaded book: its text as one list of paragraphs, chapter starts, table of contents and cover.
#pragma once

#include "core/markup.h"

#include <memory>
#include <string>
#include <vector>

namespace Reader
{
	struct TocEntry
	{
		std::string title;
		int         depth = 0;  // 0 = top level
		int         para = 0;   // index into Book::paras
	};

	struct BookMeta
	{
		std::string title, author, language;
		std::string format;      // "EPUB", "TXT", "GAME"
		std::string coverBytes;  // the encoded cover picture (JPEG / PNG / ...), empty if none
	};

	struct Book
	{
		BookMeta              meta;
		std::vector<Para>     paras;
		std::vector<int>      chapterStarts;  // paragraph indices where a new file / chapter begins (sorted, has 0)
		std::vector<TocEntry> toc;
		std::vector<int>      charsBefore;    // characters of all paragraphs before index i (size paras + 1)

		// fills charsBefore; call after paras is final
		void Finish();
		// 0..1: how far a_para is into the book
		double Fraction(int a_para) const;
		// the toc entry a_para belongs to (-1 none)
		int TocIndexFor(int a_para) const;
	};

	// paragraphs longer than this are split at a sentence end or space (keeps pages even)
	constexpr std::size_t kMaxParaBytes = 1400;

	// book loaders; a_error says why on failure (English, for the log)
	std::shared_ptr<Book> LoadEpub(const std::string& a_bytes, std::string& a_error);
	std::shared_ptr<Book> LoadTxt(const std::string& a_bytes, const std::string& a_fileStem, std::string& a_error);
	// by file extension (.epub / .txt)
	std::shared_ptr<Book> LoadBookFile(const std::string& a_pathUtf8, std::string& a_error);

	// title, author and cover only: quick, for the library
	bool ReadEpubMeta(const std::string& a_bytes, BookMeta& a_meta);
	bool ReadBookMeta(const std::string& a_pathUtf8, BookMeta& a_meta);

	// a book from the game's text pages (Fetch "book:<id>")
	std::shared_ptr<Book> BookFromPages(const std::string& a_title, const std::vector<std::string>& a_pages);

	// the picture next to a book file with the same name (.jpg / .jpeg / .png), if any
	std::string SideCover(const std::string& a_pathUtf8);
}
