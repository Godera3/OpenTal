/*
Rodent, a UCI chess playing engine derived from Sungorus 1.4
Copyright (C) 2009-2011 Pablo Vazquez (Sungorus author)
Copyright (C) 2011-2017 Pawel Koziol

Rodent is free software: you can redistribute it and/or modify it under the terms of the GNU
General Public License as published by the Free Software Foundation, either version 3 of the
License, or (at your option) any later version.

Rodent is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details.

You should have received a copy of the GNU General Public License along with this program.
If not, see <http://www.gnu.org/licenses/>.
*/

#include "rodent.h"
#include "book.h"
#include <cstdlib>

cGlobals Glob;

#ifdef USE_THREADS
    #include <list>
    std::list<cEngine> Engines(1);
#else
    cEngine EngineSingle(0);
#endif
cBitBoard BB;
cParam Par;
cMask Mask;
cDistance Dist;
sBook MainBook;
sInternalBook InternalBook;

void PrintVersion() {

    printf("id name OpenTal 2.0 - Tal Style Edition"

#ifdef DEBUG
#if INTPTR_MAX == INT64_MAX
            " 64-bit"
#else
            " 32-bit"
#endif

#if   defined(__clang__)
            " CLANG " __clang_version__
#elif defined(__MINGW32__)
            " MINGW " __VERSION__
#elif defined(__GNUC__)
            "/GCC " __VERSION__
#elif defined(_MSC_VER)
            " MSVS"
    #if   _MSC_VER == 1900
                "2015"
    #elif _MSC_VER >= 1910
                "2017"
    #endif
#endif

#if (defined(_MSC_VER) && defined(USE_MM_POPCNT)) || (defined(__GNUC__) && defined(__POPCNT__))
            " POPCNT"
#elif defined(__GNUC__) && defined(__SSSE3__) // we are using custom SSSE3 popcount implementation
            " SSSE3"
#endif
#endif

                        "\n");
}

int main() {

    // catching memory leaks using MS Visual Studio
#if defined(_MSC_VER) && !defined(NDEBUG)
    _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

    srand((unsigned int)GetMS());

    BB.Init();
    cEngine::InitSearch();
    POS::Init();
    Glob.Init();
    Par.InitTalStyle();
    Par.InitTables();
	Par.use_ponder = true;
    Mask.Init();
    Dist.Init();

	Par.use_book = true;
	Par.verbose_book = false;

    PrintOverrides(); // print books and pers paths overrides (26/08/17: linux only)

    MainBook.SetBookName("ph-tal2.bin");

    InternalBook.Init();

    TrollBrainInit();  // load the Troll's brain + archive before the first move

    UciLoop();
}

void cGlobals::Init() {

    is_testing = false;
    use_books_from_pers = true;
    show_pers_file = true;
    thread_no = 1;
	time_buffer = 50; // Small buffer to prevent time losses
	game_key = 0;

    // Clearing  and  setting threads  may  be  necessary
    // if we need a compile using a bigger default number
    // of threads for testing purposes

#ifdef USE_THREADS
    if (thread_no > 1) { //-V547 get rid of PVS Studio warning
        Engines.clear();
        for (int i = 0; i < thread_no; i++)
            Engines.emplace_back(i);
    }
#endif

    should_clear = false;
    is_console = true;
    elo_slider = true;
	multiPv = 1;
}