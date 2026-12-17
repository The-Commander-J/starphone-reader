-- StarPhone Reader: an eBook reader app for StarPhone Pro Max (Starfield), as an SFSE plugin built on CommonLibSF
includes("lib/commonlibsf")

set_project("StarPhoneReader")
set_version("0.4.3")
set_languages("c++23")
set_warnings("allextra")

add_rules("mode.debug", "mode.releasedbg")

add_requires("stb")            -- stb_image: cover pictures; stb_truetype: text in the tile view
add_requires("nlohmann_json")  -- answers from the phone, the SolNet site file
add_requires("zlib")           -- EPUB files are ZIP archives

-- the reader core: book loading, pages, the app (no game headers; also used by the test)
local core_files = { "src/core/util.cpp", "src/core/zip.cpp", "src/core/markup.cpp", "src/core/book.cpp", "src/core/gametext.cpp",
                     "src/core/image.cpp", "src/core/canvas.cpp", "src/core/audioview.cpp", "src/core/app.cpp" }

target("StarPhoneReader")
    add_rules("commonlibsf.plugin", {
        name = "StarPhoneReader",
        author = "The-Commander-J",
        description = "eBook reader app for StarPhone Pro Max"
    })
    add_files("src/plugin.cpp", core_files)
    add_includedirs("src", "include")
    add_packages("stb", "nlohmann_json", "zlib")
    add_cxflags("/utf-8")

-- ReaderTest: loads the sample books (test/data) and drives the app through a fake phone
--   xmake run ReaderTest <repo>/test/data <scratch folder>
target("ReaderTest")
    set_kind("binary")
    set_default(false)
    add_files("test/reader_test.cpp", core_files)
    add_includedirs("src")
    add_packages("stb", "nlohmann_json", "zlib")
    add_cxflags("/utf-8")
