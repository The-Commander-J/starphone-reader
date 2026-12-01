// A forgiving XML / XHTML tokenizer (EPUB files are often not quite well-formed) and the XHTML-to-paragraphs
// converter for book chapters.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Reader
{
	struct Token
	{
		enum class Kind { kText, kOpen, kClose, kEmpty };  // kEmpty: <tag/>
		Kind                               kind = Kind::kText;
		std::string                        name;   // lower case, namespace prefix removed ("dc:title" -> "title")
		std::string                        qname;  // as written, lower case ("dc:title")
		std::map<std::string, std::string> attrs;  // names lower case as written ("epub:type"), values with entities decoded
		std::string                        text;   // kText: entities decoded, white space kept

		std::string Attr(const std::string& a_name) const
		{
			const auto it = attrs.find(a_name);
			return it == attrs.end() ? std::string() : it->second;
		}
	};

	// comments, <?...?>, <!DOCTYPE ...> are skipped; CDATA becomes text
	std::vector<Token> Tokenize(std::string_view a_xml);

	// &amp; &#228; &#xE4; and the HTML named entities books use
	std::string DecodeEntities(std::string_view a_text);

	// one paragraph of a chapter
	struct Para
	{
		enum Kind : uint8_t { kText = 0, kHeading = 1, kBreak = 2 };  // kBreak: a scene break ("* * *")
		std::string text;
		uint8_t     kind = kText;
	};

	struct HtmlText
	{
		std::vector<Para>          paras;
		std::map<std::string, int> anchors;  // id attribute -> index of the paragraph it starts in (or before)
		std::string                title;    // <title>
	};

	// the readable text of an XHTML document: block elements become paragraphs, <h1>..<h6> headings, list items get
	// a bullet, <br> splits a paragraph, scripts / styles are dropped
	HtmlText HtmlToText(std::string_view a_xhtml);
}
