/* crates/component/src/diff - parser, conflicts, inline runs, row projection,
   and pointer selection. */

#include "Test.h"

#include <math.h>

using namespace gpui;
using namespace gpui::component;

static void FreeFiles(Vec<DiffFile*>& files) {
    for (int i = 0; i < len(files); i++) delete files[i];
    VecClear(files);
}

static bool Parse(const char* patch, Vec<DiffFile*>* out) {
    DiffParseError error;
    bool ok = DiffFile::Parse(Str(patch), out, &error);
    if (!ok) FreeFiles(*out);
    return ok;
}

// parser_tests.rs source_lines_come_in_unified_order_with_their_positions.
static void SourceLinesComeInUnifiedOrderWithTheirPositions() {
    Vec<DiffFile*> files;
    const char* patch =
        "--- a/src/a.rs\n+++ b/src/a.rs\n"
        "@@ -10,3 +20,3 @@ fn first\n"
        " keep\n-old\n+new\n tail\n";
    utassert(Parse(patch, &files));
    utassert(len(files) == 1);
    struct Expected {
        DiffSide side;
        size_t number;
        const char* text;
    };
    const Expected lines[] = {
        {DiffSide::Modified, 20, "keep"},
        {DiffSide::Original, 11, "old"},
        {DiffSide::Modified, 21, "new"},
        {DiffSide::Modified, 22, "tail"},
    };
    int index = 0;
    if (len(files) == 1) {
        files[0]->SourceLines([&](DiffLinePosition position, Str text) {
            utassert(StrEq(position.Path(), StrL("src/a.rs")));
            utassert(index < dimofi(lines));
            if (index >= dimofi(lines)) return;
            const Expected& expected = lines[index++];
            utassert(position.Side() == expected.side);
            utassert(position.Line() == expected.number);
            utassert(StrEq(text, expected.text));
        });
    }
    utassert(index == dimofi(lines));
    FreeFiles(files);
}

static bool ParseErr(const char* patch) {
    Vec<DiffFile*> files;
    DiffParseError error;
    bool ok = DiffFile::Parse(Str(patch), &files, &error);
    FreeFiles(files);
    return !ok && error.Line() > 0 && len(error.Message()) > 0;
}

static bool Same(Str a, const char* b) {
    return StrEq(a, b);
}

static int CodeRows(const DiffState* state, int file) {
    int n = 0;
    for (int i = 0; i < state->RowCount(); i++) {
        const DiffRow& row = state->Rows()[i];
        if (row.kind == DiffRowKind::Code && row.file == file) n++;
    }
    return n;
}

static int FoldCount(const DiffState* state) {
    int n = 0;
    for (int i = 0; i < state->RowCount(); i++)
        if (state->Rows()[i].kind == DiffRowKind::Fold) n++;
    return n;
}

static bool FoldAt(const DiffState* state, int n, int start, int end) {
    int seen = 0;
    for (int i = 0; i < state->RowCount(); i++) {
        const DiffRow& row = state->Rows()[i];
        if (row.kind != DiffRowKind::Fold) continue;
        if (seen == n) return row.pairsStart == start && row.pairsEnd == end;
        seen++;
    }
    return false;
}

struct DiffFix {
    App* app = nullptr;
    Arena* a = nullptr;
    Entity<DiffState> entity;
    DiffState* state = nullptr;
    Ctx cx = {};
    DiffFix() {
        app = TestAppNew();
        a = ArenaNew();
        entity = EntityNew<DiffState>(app);
        state = entity.Get(app);
        state->Bind(app, entity);
        cx.app = app;
        cx.a = a;
        cx.self = entity.id;
    }
    ~DiffFix() {
        TestAppFree(app);
        ArenaDelete(a);
    }
    bool Load(const char* patch) { return LoadStr(Str(patch)); }
    bool LoadStr(Str patch) {
        Vec<DiffFile*> files;
        DiffParseError error;
        if (!DiffFile::Parse(patch, &files, &error)) {
            FreeFiles(files);
            return false;
        }
        state->SetFiles(files.els, len(files), &cx);
        return true;
    }
};

static void TestParser() {
    TestSuite("diff parser");
    Vec<DiffFile*> files;
    const char* sparse =
        "--- a/src/a.rs\n+++ b/src/a.rs\n@@ -10,2 +20,2 @@ fn first\n "
        "keep\n-old\n+new\n"
        "@@ -100 +110 @@\n-last\n+next\n";
    utassert(Parse(sparse, &files) && len(files) == 1);
    DiffFile* doc = files[0];
    utassert(doc->Additions() == 2 && doc->Deletions() == 2);
    utassert(doc->LinesCount(DiffSide::Original) == 3);
    utassert(doc->LineNumber(DiffSide::Modified, 1) == 21);
    utassert(doc->LineIndex(DiffSide::Original, 100) == 2);
    utassert(doc->LineIndex(DiffSide::Original, 50) < 0);
    Arena* a = ArenaNew();
    utassert(Same(doc->TextForLines(a, DiffSide::Original, 1, 200),
                  "keep\nold\nlast\n"));
    utassert(doc->Hunks()[1].pairsStart == 2);
    utassert(doc->LineNumberDigits() == 3);
    ArenaDelete(a);
    FreeFiles(files);

    const char* multi =
        "diff --git a/new b/new\nnew file mode 100644\n--- /dev/null\n+++ "
        "b/new\n@@ -0,0 +1 @@\n+added\n"
        "diff --git a/old b/old\ndeleted file mode 100644\n--- a/old\n+++ "
        "/dev/null\n@@ -1 +0,0 @@\n-deleted\n"
        "diff --git a/from b/to\nsimilarity index 100%\nrename from "
        "from\nrename to to\n"
        "diff --git a/pic b/pic\nBinary files a/pic and b/pic differ\n";
    utassert(Parse(multi, &files) && len(files) == 4);
    Str path;
    utassert(!files[0]->OriginalPath(&path) && Same(files[0]->Path(), "new"));
    utassert(!files[1]->ModifiedPath(&path) && Same(files[1]->Path(), "old"));
    utassert(files[2]->OriginalPath(&path) && Same(path, "from"));
    utassert(files[2]->ModifiedPath(&path) && Same(path, "to"));
    utassert(files[2]->HasChanges());
    utassert(files[3]->IsBinary() &&
             files[3]->LinesCount(DiffSide::Original) == 0);
    utassert(files[0]->Status() == DiffFileStatus::Added);
    utassert(files[1]->Status() == DiffFileStatus::Deleted);
    utassert(files[2]->Status() == DiffFileStatus::Renamed);
    FreeFiles(files);

    utassert(
        Parse("--- a/a\n+++ b/a\n@@ -1 +1 @@\n-old\n\\ No newline at end of "
              "file\n+new\n"
              "\\ No newline at end of file\n",
              &files));
    utassert(Same(files[0]->Source(DiffSide::Original), "old"));
    utassert(Same(files[0]->Source(DiffSide::Modified), "new"));
    FreeFiles(files);
    utassert(Parse("--- a/a\n+++ b/a\n@@ -1 +1 @@\n-old\r\n+new\r\n", &files));
    utassert(Same(files[0]->Source(DiffSide::Original), "old\r\n"));
    FreeFiles(files);
    utassert(
        Parse("--- a/a\r\n+++ b/a\r\n@@ -1 +1 @@\r\n-old\r\n+new\r\n", &files));
    utassert(Same(files[0]->Source(DiffSide::Original), "old\n"));
    FreeFiles(files);

    utassert(
        Parse("diff --git \"a/\\344\\270\\255.rs\" \"b/\\344\\270\\255.rs\"\n"
              "--- \"a/\\344\\270\\255.rs\"\n+++ \"b/\\344\\270\\255.rs\"\n"
              "@@ -1,2 +1,2 @@\n --- source text\n-old\n+new\n",
              &files));
    utassert(files[0]->OriginalPath(&path) && Same(path, "中.rs"));
    utassert(StrStartsWith(files[0]->Source(DiffSide::Original),
                           "--- source text\n"));
    FreeFiles(files);

    const char* mail =
        "From 1a2b Mon Sep 17 00:00:00 2001\nSubject: [PATCH 1/2] "
        "Change\n\n---\n a.rs | 2 +-\n"
        " 1 file changed\n\ndiff --git a/a.rs b/a.rs\n--- a/a.rs\n+++ "
        "b/a.rs\n@@ -1 +1 @@\n-old\n+new\n"
        "-- \n2.47.0\n\nFrom 3c4d Mon Sep 17 00:00:00 2001\nSubject: [PATCH "
        "2/2] Again\n\n---\n"
        " b.rs | 2 +-\n\ndiff --git a/b.rs b/b.rs\n--- a/b.rs\n+++ b/b.rs\n@@ "
        "-1 +1 @@\n-before\n+after\n"
        "--\n2.47.0\n";
    utassert(Parse(mail, &files) && len(files) == 2);
    utassert(Same(files[0]->Path(), "a.rs") && Same(files[1]->Path(), "b.rs"));
    utassert(Same(files[1]->Source(DiffSide::Modified), "after\n"));
    FreeFiles(files);

    const char* headers[][3] = {
        {"a/src/a.rs b/src/a.rs", "a/src/a.rs", "b/src/a.rs"},
        {"i/src/a.rs w/src/a.rs", "i/src/a.rs", "w/src/a.rs"},
        {"c/src/a.rs i/src/a.rs", "c/src/a.rs", "i/src/a.rs"},
        {"src/a.rs src/a.rs", "src/a.rs", "src/a.rs"},
        {"a/dir with space/a.rs b/dir with space/a.rs", "a/dir with space/a.rs",
         "b/dir with space/a.rs"},
    };
    for (int i = 0; i < 5; i++) {
        TempStr patch =
            fmt("diff --git %s\nindex 1..2 100644\n--- %s\n+++ %s\n@@ -1 +1 "
                "@@\n-old\n+new\n",
                Str(headers[i][0]), Str(headers[i][1]), Str(headers[i][2]));
        utassert(Parse(patch.s, &files));
        const char* expected = i == 4 ? "dir with space/a.rs" : "src/a.rs";
        utassert(files[0]->OriginalPath(&path) && Same(path, expected));
        utassert(files[0]->ModifiedPath(&path) && Same(path, expected));
        FreeFiles(files);
    }
    utassert(Parse(
        "diff --git src/run.sh src/run.sh\nold mode 100644\nnew mode 100755\n",
        &files));
    utassert(Same(files[0]->Path(), "src/run.sh"));
    FreeFiles(files);

    utassert(Parse(
        "--- a/notes.txt\n+++ a/notes.txt\n@@ -1 +1 @@\n-old\n+new\n", &files));
    utassert(Same(files[0]->Path(), "a/notes.txt"));
    FreeFiles(files);
    utassert(Parse(
        "--- a/notes.txt\n+++ b/notes.txt\n@@ -1 +1 @@\n-old\n+new\n", &files));
    utassert(Same(files[0]->Path(), "notes.txt"));
    FreeFiles(files);

    utassert(Parse("--- a/a\n+++ b/a\n@@ -1,3 +1,3 @@\n first\n\n-old\n+new\n",
                   &files));
    utassert(Same(files[0]->Source(DiffSide::Original), "first\n\nold\n"));
    utassert(Same(files[0]->Source(DiffSide::Modified), "first\n\nnew\n"));
    FreeFiles(files);
    utassert(
        Parse("--- a/a\n+++ b/a\n@@ -1 +1 @@\n-old\n+new\n\n--- a/b\n+++ "
              "b/b\n@@ -1 +1 @@\n-x\n+y\n",
              &files));
    utassert(len(files) == 2);
    FreeFiles(files);

    const char* bad[] = {
        "--- a/a\n+++ b/a\n@@ -1,2 +1,2 @@\n-old\n+new\n",
        "--- a/a\n+++ b/a\n@@ -1 +1 @@\n-old\n+new\n+extra\n",
        "--- a/a\n+++ b/a\n@@ -1 +1 @@\n same\n@@ -1 +2 @@\n again\n",
        "--- a/a\n+++ b/a\n@@ -18446744073709551615 +1 @@\n-old\n+new\n",
        "diff --cc a.rs\n@@@ -1 -1 +1 @@@\n",
        "--- /dev/null\n+++ b/a\n@@ -1 +1 @@\n-old\n+new\n",
    };
    for (int i = 0; i < 6; i++) utassert(ParseErr(bad[i]));

    // invalid_hunk_prefixes_return_an_error_without_slicing_unicode
    const char* prefixes[] = {"é", "中", "😀", "?"};
    for (int i = 0; i < 4; i++) {
        TempStr patch =
            fmt("--- a/a\n+++ b/a\n@@ -1 +1 @@\n%sinvalid\n", Str(prefixes[i]));
        Vec<DiffFile*> rejected;
        DiffParseError error;
        utassert(!DiffFile::Parse(patch, &rejected, &error));
        FreeFiles(rejected);
        utassert(error.Line() == 4);
        utassert(Same(error.Message(),
                      "hunk ended before its declared line counts"));
    }

    // valid_hunk_prefixes_preserve_unicode_source
    utassert(
        Parse("--- a/a\n+++ b/a\n@@ -1,2 +1,2 @@\n é\n-中\n+😀\n", &files));
    utassert(Same(files[0]->Source(DiffSide::Original), "é\n中\n"));
    utassert(Same(files[0]->Source(DiffSide::Modified), "é\n😀\n"));
    FreeFiles(files);

    utassert(Parse("", &files) && len(files) == 0);
    FreeFiles(files);
}

// Sparse coordinates have the width of Rust's usize, even though the file
// holds only the lines supplied by the patch.
static void SparseHunksKeepPlatformSizedLineNumbers() {
    DiffFix fix;
    constexpr size_t first = SIZE_MAX - 2;
    constexpr size_t last = SIZE_MAX - 1;
    Str path = StrL("wide.txt");
    bool loaded =
        fix.LoadStr(fmt("--- a/wide.txt\n+++ b/wide.txt\n@@ -1 +1 @@\n top\n"
                        "@@ -%zu,2 +%zu,2 @@\n keep\n-old\n+new\n"
                        "@@ -%zu,0 +%zu,0 @@\n",
                        first, first, last, last));
    utassert(loaded && len(fix.state->files) == 1);
    if (!loaded || len(fix.state->files) != 1) return;
    DiffState* state = fix.state;
    const DiffFile* file = state->FileAt(0);
    utassert(file->LinesCount(DiffSide::Modified) == 3 &&
             file->HunkCount() == 3);
    if (file->LinesCount(DiffSide::Modified) != 3 || file->HunkCount() != 3)
        return;
    utassert(file->LineNumber(DiffSide::Modified, 2) == last);
    utassert(file->LineIndex(DiffSide::Original, first) == 1);
    utassert(file->LineIndex(DiffSide::Modified, SIZE_MAX) == -1);
    utassert(file->LineNumberDigits() == len(fmt("%zu", last)));
    utassert(file->Hunks()[1]
                 .HiddenLinesBefore(&file->Hunks()[0]) == first - 2);
    utassert(file->Hunks()[2].originalLinesEnd == SIZE_MAX);
    auto target = DiffLinePosition::New(path, DiffSide::Modified, last);
    utassert(state->HasLine(target));
    state->SetFileCollapsed(path, true, &fix.cx);
    state->ScrollToLine(target, &fix.cx);
    utassert(!state->IsFileCollapsed(path) && state->ScrollItem() > 0);
    state->SetSelectedLines(
        true, DiffLineRange::New(path, DiffSide::Modified, SIZE_MAX, 2),
        &fix.cx);
    utassert(state->SelectedLines().start == first);
    utassert(state->SelectedLines().end == last);
    utassert(Same(state->SelectedText(fix.a), "keep\nnew\n"));
    state->BeginLineSelection(target, false, &fix.cx);
    state->EndLineSelection(&fix.cx);
    utassert(len(state->emitted) > 0);
    if (len(state->emitted)) {
        const DiffEvent& event = state->emitted[len(state->emitted) - 1];
        utassert(event.kind == DiffEventKind::SelectionEnded &&
                 event.start == last && event.end == last);
    }

    auto truncated = DiffParseOptions::New().TruncatedHunks(true);
    DiffParseError error;
    Vec<DiffFile*> files;
    Str shortPatch =
        fmt("--- a/wide.txt\n+++ b/wide.txt\n"
            "@@ -1,%zu +1,%zu @@\n only\n",
            last, last);
    utassert(!DiffFile::Parse(shortPatch, &files, &error));
    FreeFiles(files);
    utassert(DiffFile::ParseWith(shortPatch, truncated, &files, &error));
    if (len(files)) {
        utassert(files[0]->IsTruncated());
        utassert(files[0]->LinesCount(DiffSide::Original) == 1);
        utassert(files[0]->Hunks()[0].originalLinesEnd == 2);
    }
    FreeFiles(files);

    Str overflow =
        fmt("--- a/wide.txt\n+++ b/wide.txt\n@@ -%zu,2 +1 @@\n", last);
    utassert(!DiffFile::ParseWith(overflow, truncated, &files, &error));
    FreeFiles(files);
    overflow =
        fmt("--- a/wide.txt\n+++ b/wide.txt\n@@ -%zu,0 +1 @@\n", SIZE_MAX);
    utassert(!DiffFile::ParseWith(overflow, truncated, &files, &error));
    FreeFiles(files);

    DiffExcerpt part{first, StrL("one\ntwo\nthree\n")};
    DiffFile* excerpt = DiffFile::Excerpts(path, &part, 1);
    utassert(excerpt->LineNumber(DiffSide::Modified, 2) == SIZE_MAX);
    utassert(
        Same(excerpt->TextForLines(fix.a, DiffSide::Modified, last, SIZE_MAX),
             "two\nthree\n"));
    delete excerpt;
}

// truncated_hunks_count_the_lines_present
// truncated_hunks_keep_structural_errors
// non_ascii_lines_after_a_short_hunk_do_not_panic
// truncated_unified_hunks_stop_before_the_next_file_headers
// empty_truncated_hunks_preserve_order_on_both_sides
static void TestTruncatedHunks() {
    TestSuite("diff truncated hunks");
    DiffParseOptions truncated = DiffParseOptions::New().TruncatedHunks(true);
    utassert(truncated.HasTruncatedHunks());
    utassert(!DiffParseOptions::New().HasTruncatedHunks());

    const char* patch =
        "diff --git a/a b/a\n--- a/a\n+++ b/a\n@@ -1,9 +1,9 @@\n keep\n-old\n"
        "+new\ndiff --git a/b b/b\n--- a/b\n+++ b/b\n@@ -1,5 +1,5 @@\n-x\n"
        "+y\n@@ -10,5 +10,5 @@\n first\n\n-z\n+w\n";
    Vec<DiffFile*> files;
    utassert(!Parse(patch, &files));
    DiffParseError error;
    utassert(DiffFile::ParseWith(Str(patch), truncated, &files, &error));
    utassert(len(files) == 2);
    utassert(files[0]->IsTruncated() && files[1]->IsTruncated());
    utassert(files[0]->Additions() == 1 && files[0]->Deletions() == 1);
    utassert(Same(files[0]->Source(DiffSide::Original), "keep\nold\n"));
    utassert(Same(files[0]->Source(DiffSide::Modified), "keep\nnew\n"));
    utassert(files[1]->Additions() == 2 && files[1]->Deletions() == 2);
    utassert(Same(files[1]->Source(DiffSide::Original), "x\nfirst\n\nz\n"));
    utassert(files[1]->LineNumber(DiffSide::Original, 3) == 12);
    utassert(files[1]->LineNumber(DiffSide::Modified, 3) == 12);
    utassert(files[1]->Hunks()[1].HiddenLinesBefore(&files[1]->Hunks()[0]) ==
             8);
    FreeFiles(files);

    const char* complete = "--- a/a\n+++ b/a\n@@ -1 +1 @@\n-old\n+new\n";
    utassert(DiffFile::ParseWith(Str(complete), truncated, &files, &error));
    utassert(!files[0]->IsTruncated());
    FreeFiles(files);
    utassert(Parse(complete, &files) && !files[0]->IsTruncated());
    FreeFiles(files);

    const char* bad[] = {
        "--- a/a\n+++ b/a\n@@ -1 +1 @@\n-old\n+new\n+extra\n",
        "--- a/a\n+++ b/a\n@@ -1 +1 @@\n same\n@@ -1 +2 @@\n again\n",
        "--- a/a\n+++ b/a\n@@ -18446744073709551615,2 +1,2 @@\n a\n",
        "--- a/a\n+++ b/a\n@@ -18446744073709551615,0 +1,2 @@\n",
        "--- a/a\n+++ b/a\n@@ -x +1 @@\n a\n",
        "--- \"a/\\q\"\n+++ b/a\n@@ -1,3 +1,3 @@\n a\n",
        "--- /dev/null\n+++ b/a\n@@ -1,2 +1,2 @@\n a\n",
    };
    for (const char* invalid : bad) {
        utassert(!DiffFile::ParseWith(Str(invalid), truncated, &files, &error));
        FreeFiles(files);
        utassert(error.Line() > 0 && len(error.Message()) > 0);
    }

    const char* nonAscii = "--- a/a\n+++ b/a\n@@ -1,2 +1,2 @@\n-old\n+new\n…\n";
    utassert(!Parse(nonAscii, &files));
    utassert(DiffFile::ParseWith(Str(nonAscii), truncated, &files, &error));
    utassert(files[0]->IsTruncated());
    utassert(Same(files[0]->Source(DiffSide::Original), "old\n"));
    utassert(Same(files[0]->Source(DiffSide::Modified), "new\n"));
    FreeFiles(files);

    const char* unified =
        "--- a/a\n+++ b/a\n@@ -1,9 +1,9 @@\n keep\n--- a/b\n+++ b/b\n@@ -10 "
        "+10 @@\n-old\n+new\n";
    utassert(DiffFile::ParseWith(Str(unified), truncated, &files, &error));
    utassert(len(files) == 2);
    utassert(Same(files[0]->Path(), "a") && files[0]->IsTruncated());
    utassert(Same(files[0]->Source(DiffSide::Original), "keep\n"));
    utassert(Same(files[0]->Source(DiffSide::Modified), "keep\n"));
    utassert(Same(files[1]->Path(), "b") && !files[1]->IsTruncated());
    utassert(Same(files[1]->Source(DiffSide::Original), "old\n"));
    utassert(Same(files[1]->Source(DiffSide::Modified), "new\n"));
    FreeFiles(files);

    const char* headerSource =
        "--- a/a\n+++ b/a\n@@ -1,2 +1,2 @@\n--- source\n+++ source\n tail\n";
    utassert(DiffFile::ParseWith(Str(headerSource), truncated, &files, &error));
    utassert(len(files) == 1 && !files[0]->IsTruncated());
    utassert(Same(files[0]->Source(DiffSide::Original), "-- source\ntail\n"));
    utassert(Same(files[0]->Source(DiffSide::Modified), "++ source\ntail\n"));
    FreeFiles(files);

    const char* nexts[] = {"@@ -1 +1 @@", "@@ -10 +1 @@", "@@ -1 +10 @@"};
    for (int i = 0; i < 3; i++) {
        TempStr backwards = fmt(
            "--- a/a\n+++ b/a\n@@ -10,2 +10,2 @@\n%s\n same\n", Str(nexts[i]));
        utassert(!DiffFile::ParseWith(backwards, truncated, &files, &error));
        FreeFiles(files);
        utassert(error.Line() == 4);
        utassert(Same(error.Message(), "overlapping or unordered hunks"));
    }
    const char* forward =
        "--- a/a\n+++ b/a\n@@ -10,2 +10,2 @@\n@@ -20 +20 @@\n same\n";
    utassert(DiffFile::ParseWith(Str(forward), truncated, &files, &error));
    utassert(files[0]->IsTruncated());
    utassert(files[0]->LineNumber(DiffSide::Original, 0) == 20);
    FreeFiles(files);

    DiffFile* unchanged = DiffFile::Unchanged(StrL("a"), StrL("one\n"));
    utassert(!unchanged->IsTruncated());
    delete unchanged;
    DiffFile* conflicts =
        DiffFile::ParseConflicts(StrL("a"), StrL("plain\n"), &error);
    utassert(conflicts && !conflicts->IsTruncated());
    delete conflicts;
}

static void TestConflictsAndLanguage() {
    TestSuite("diff conflicts");
    DiffFile* file =
        DiffFile::Unchanged(StrL("src/lib.rs"), StrL("one\r\ntwo\nlast"));
    utassert(file->Status() == DiffFileStatus::Unchanged &&
             !file->HasChanges());
    utassert(file->LinesCount(DiffSide::Modified) == 3);
    utassert(file->LinesCount(DiffSide::Original) == 0);
    Arena* a = ArenaNew();
    utassert(Same(file->TextForLines(a, DiffSide::Modified, 1, 3),
                  "one\r\ntwo\nlast"));
    delete file;
    file = DiffFile::Unchanged(StrL("empty"), StrL(""));
    utassert(file->PairCount() == 0);
    delete file;

    const char* merge =
        "fn retry() {\n<<<<<<< HEAD\n    3\n=======\n    5\n>>>>>>> "
        "feature\n}\n";
    DiffParseError error;
    file = DiffFile::ParseConflicts(StrL("src/retry.rs"), Str(merge), &error);
    utassert(file && file->Status() == DiffFileStatus::Conflicted);
    utassert(file->Lines(DiffSide::Modified)[0].lineNumber == 1);
    utassert(file->Lines(DiffSide::Modified)[1].lineNumber == 3);
    utassert(file->Lines(DiffSide::Modified)[2].lineNumber == 5);
    utassert(file->Lines(DiffSide::Modified)[3].lineNumber == 7);
    int start = 0;
    int end = 0;
    utassert(file->Conflicts()[0]
                 .Part(DiffConflictPart::Current, &start, &end) &&
             start == 1 && end == 2);
    utassert(file->Conflicts()[0]
                 .Part(DiffConflictPart::Incoming, &start, &end) &&
             start == 2 && end == 3);
    utassert(
        Same(file->Conflicts()[0].Label(DiffConflictPart::Current), "HEAD"));
    utassert(Same(file->Conflicts()[0].Label(DiffConflictPart::Incoming),
                  "feature"));
    utassert(file->Conflicts()[0].PartOf(2) == DiffConflictPart::Incoming);
    utassert(file->Pairs()[1].changed && !file->Pairs()[0].changed);
    file->Conflicts()[0].Lines(&start, &end);
    utassert(start == 2 && end == 7);
    file->Conflicts()[0].CurrentLines(&start, &end);
    utassert(start == 3 && end == 4);
    file->Conflicts()[0].IncomingLines(&start, &end);
    utassert(start == 5 && end == 6);
    utassert(!file->Conflicts()[0].BaseLines(&start, &end));
    utassert(!file->Conflicts()[0].BaseLabel(nullptr));
    utassert(Same(file->Conflicts()[0].CurrentLabel(), "HEAD"));
    utassert(Same(file->Conflicts()[0].IncomingLabel(), "feature"));
    delete file;

    file = DiffFile::ParseConflicts(
        StrL("a.txt"),
        StrL("<<<<<<< ours\na\n||||||| base\nb\n=======\nc\n>>>>>>> theirs\n"),
        &error);
    utassert(file);
    utassert(file->Conflicts()[0].Part(DiffConflictPart::Base, &start, &end) &&
             start == 1 && end == 2);
    utassert(Same(file->Conflicts()[0].Label(DiffConflictPart::Base), "base"));
    file->Conflicts()[0].Lines(&start, &end);
    utassert(start == 1 && end == 8);
    file->Conflicts()[0].CurrentLines(&start, &end);
    utassert(start == 2 && end == 3);
    utassert(file->Conflicts()[0].BaseLines(&start, &end) && start == 4 &&
             end == 5);
    file->Conflicts()[0].IncomingLines(&start, &end);
    utassert(start == 6 && end == 7);
    Str baseLabel;
    utassert(file->Conflicts()[0].BaseLabel(&baseLabel) &&
             Same(baseLabel, "base"));
    delete file;
    file = DiffFile::ParseConflicts(
        StrL("empty.txt"),
        StrL("<<<<<<< ours\n||||||| base\n=======\n>>>>>>> theirs\n"), &error);
    utassert(file);
    file->Conflicts()[0].Lines(&start, &end);
    utassert(start == 1 && end == 5);
    file->Conflicts()[0].CurrentLines(&start, &end);
    utassert(start == 2 && end == 2);
    utassert(file->Conflicts()[0].BaseLines(&start, &end) && start == 3 &&
             end == 3);
    file->Conflicts()[0].IncomingLines(&start, &end);
    utassert(start == 4 && end == 4);
    delete file;
    utassert(!DiffFile::ParseConflicts(StrL("a.txt"), StrL("<<<<<<< a\nx\n"),
                                       &error) &&
             error.Line() > 0);
    utassert(!DiffFile::ParseConflicts(StrL("a.txt"),
                                       StrL("<<<<<<< a\n<<<<<<< b\n"), &error));
    utassert(!DiffFile::ParseConflicts(StrL("a.txt"), StrL(">>>>>>> stray\n"),
                                       &error));
    file = DiffFile::ParseConflicts(StrL("a.md"), StrL("title\n=======\n"),
                                    &error);
    utassert(file);
    delete file;

    file = DiffFile::Unchanged(StrL("src/main.RS"), StrL("a"));
    utassert(Same(file->Language(), "rust"));
    delete file;
    Vec<DiffFile*> files;
    utassert(Parse(
        "--- a/src/main.RS\n+++ b/src/main.RS\n@@ -1 +1 @@\n-a\n+b\n", &files));
    utassert(Same(files[0]->Language(), "rust"));
    utassert(Same(files[0]->WithLanguage(StrL("text"))->Language(), "text"));
    FreeFiles(files);
    utassert(Parse("--- a/notes\n+++ b/notes\n@@ -1 +1 @@\n-a\n+b\n", &files));
    utassert(Same(files[0]->Language(), "text"));
    utassert(Same(files[0]->WithLanguage(StrL("rust"))->Language(), "rust"));
    FreeFiles(files);
    utassert(
        Parse("--- a/src/components/App.jsx\n+++ b/src/components/App.jsx\n@@ "
              "-1 +1 @@\n-a\n+b\n",
              &files));
    utassert(Same(files[0]->Language(), "javascript"));
    FreeFiles(files);
    utassert(Parse(
        "--- a/CMakeLists.txt\n+++ b/CMakeLists.txt\n@@ -1 +1 @@\n-a\n+b\n",
        &files));
    utassert(Same(files[0]->Language(), "cmake"));
    FreeFiles(files);
    ArenaDelete(a);
}

static bool RunsEq(const Vec<DiffRun>& runs, int n, const int* expect) {
    if (len(runs) != n) return false;
    for (int i = 0; i < n; i++) {
        if (runs[i].start != expect[i * 2] || runs[i].end != expect[i * 2 + 1])
            return false;
    }
    return true;
}

static void TestInlineAndRows() {
    TestSuite("diff rows");
    Vec<DiffRun> oldRuns;
    Vec<DiffRun> newRuns;
    DiffChangedRuns(StrL("let total = price * count;"),
                    StrL("let total = cost * quantity;"), DiffInlineUnit::Word,
                    &oldRuns, &newRuns);
    const int oldExpect[] = {12, 17, 20, 25};
    const int newExpect[] = {12, 16, 19, 27};
    utassert(RunsEq(oldRuns, 2, oldExpect));
    utassert(RunsEq(newRuns, 2, newExpect));
    VecClear(oldRuns);
    VecClear(newRuns);
    DiffChangedRuns(StrL("a b c"), StrL("a x y c"), DiffInlineUnit::Word,
                    &oldRuns, &newRuns);
    const int replacedWord[] = {2, 3};
    const int replacementWords[] = {2, 5};
    utassert(RunsEq(oldRuns, 1, replacedWord));
    utassert(RunsEq(newRuns, 1, replacementWords));

    // Repeated matches admit several shortest paths. Pin similar's choice.
    DiffChangedRuns(StrL("ABACAB"), StrL("ACABAC"), DiffInlineUnit::Character,
                    &oldRuns, &newRuns);
    const int repeatedOld[] = {4, 6};
    const int repeatedNew[] = {1, 3};
    utassert(RunsEq(oldRuns, 1, repeatedOld));
    utassert(RunsEq(newRuns, 1, repeatedNew));
    VecClear(oldRuns);
    VecClear(newRuns);
    DiffChangedRuns(StrL("colour"), StrL("color"), DiffInlineUnit::Character,
                    &oldRuns, &newRuns);
    utassert(len(oldRuns) == 1 && oldRuns[0].start == 4 &&
             oldRuns[0].end == 5 && len(newRuns) == 0);
    VecClear(oldRuns);
    VecClear(newRuns);
    DiffChangedRuns(StrL("alpha"), StrL("zzzzzzzzz"), DiffInlineUnit::Word,
                    &oldRuns, &newRuns);
    utassert(len(oldRuns) == 0 && len(newRuns) == 0);

    DiffChangedRuns(StrL("a verylongchangedword"),
                    StrL("a completelydifferentword"), DiffInlineUnit::Word,
                    &oldRuns, &newRuns);
    utassert(len(oldRuns) == 1 && oldRuns[0].start == 2);
    utassert(len(newRuns) == 1 && newRuns[0].start == 2);

    // similar::TextDiff::from_unicode_words keeps punctuation inside a word.
    DiffChangedRuns(StrL("they can't go"), StrL("they won't go"),
                    DiffInlineUnit::Word, &oldRuns, &newRuns);
    const int contraction[] = {5, 10};
    utassert(RunsEq(oldRuns, 1, contraction));
    utassert(RunsEq(newRuns, 1, contraction));
    DiffChangedRuns(StrL("value 1.5 kg"), StrL("value 1.7 kg"),
                    DiffInlineUnit::Word, &oldRuns, &newRuns);
    const int decimal[] = {6, 9};
    utassert(RunsEq(oldRuns, 1, decimal));
    utassert(RunsEq(newRuns, 1, decimal));

    DiffChangedRuns(StrL("你好世界"), StrL("您好世界"), DiffInlineUnit::Word,
                    &oldRuns, &newRuns);
    const int firstIdeograph[] = {0, 3};
    utassert(RunsEq(oldRuns, 1, firstIdeograph));
    utassert(RunsEq(newRuns, 1, firstIdeograph));
    DiffChangedRuns(StrL("結果👩‍💻"), StrL("結果👩‍🔬"),
                    DiffInlineUnit::Word, &oldRuns, &newRuns);
    const int emojiSequence[] = {6, 17};
    utassert(RunsEq(oldRuns, 1, emojiSequence));
    utassert(RunsEq(newRuns, 1, emojiSequence));

    DiffChangedRuns(StrL("xe\xcc\x81y"), StrL("xe\xcc\x80y"),
                    DiffInlineUnit::Character, &oldRuns, &newRuns);
    const int wholeGrapheme[] = {1, 4};
    utassert(RunsEq(oldRuns, 1, wholeGrapheme));
    utassert(RunsEq(newRuns, 1, wholeGrapheme));
    DiffChangedRuns(StrL("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb"
                         "ABCDEFGH"),
                    StrL("\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb"
                         "12345678"),
                    DiffInlineUnit::Character, &oldRuns, &newRuns);
    utassert(len(oldRuns) == 0 && len(newRuns) == 0);
    char longOld[512];
    char longNew[sizeof(longOld)];
    memset(longOld, 'a', sizeof(longOld));
    memcpy(longNew, longOld, sizeof(longOld));
    longNew[450] = 'b';
    DiffChangedRuns(Str(longOld, dimofi(longOld)),
                    Str(longNew, dimofi(longNew)), DiffInlineUnit::Character,
                    &oldRuns, &newRuns);
    const int afterLongPrefix[] = {450, 451};
    utassert(RunsEq(oldRuns, 1, afterLongPrefix));
    utassert(RunsEq(newRuns, 1, afterLongPrefix));

    // The common text lies between edits, so trimming the ends cannot
    // reduce the comparison to a small window.
    memset(longOld, 'a', sizeof(longOld));
    memcpy(longNew, longOld, sizeof(longOld));
    longOld[0] = longOld[511] = 'x';
    longNew[0] = longNew[511] = 'y';
    DiffChangedRuns(Str(longOld, dimofi(longOld)),
                    Str(longNew, dimofi(longNew)), DiffInlineUnit::Character,
                    &oldRuns, &newRuns);
    const int ends[] = {0, 1, 511, 512};
    utassert(RunsEq(oldRuns, 2, ends));
    utassert(RunsEq(newRuns, 2, ends));

    Vec<DiffChunk> chunks;
    DiffDisplayChunks(StrL(""), &chunks);
    utassert(len(chunks) == 0);
    DiffDisplayChunks(StrL("é👩‍💻中"), &chunks);
    utassert(len(chunks) == 1 && chunks[0].start == 0 &&
             chunks[0].end == len(StrL("é👩‍💻中")));

    const char* status =
        "diff --git a/new b/new\nnew file mode 100644\n--- /dev/null\n+++ "
        "b/new\n@@ -0,0 +1 @@\n+a\n"
        "diff --git a/old b/old\ndeleted file mode 100644\n--- a/old\n+++ "
        "/dev/null\n@@ -1 +0,0 @@\n-a\n"
        "diff --git a/from b/to\nsimilarity index 100%\nrename from "
        "from\nrename to to\n"
        "diff --git a/src b/copy\nsimilarity index 100%\ncopy from src\ncopy "
        "to copy\n"
        "diff --git a/edit b/edit\n--- a/edit\n+++ b/edit\n@@ -5,2 +5,2 @@\n "
        "x\n-y\n+z\n@@ -20 +20 @@\n-p\n+q\n";
    Vec<DiffFile*> files;
    utassert(Parse(status, &files) && len(files) == 5);
    utassert(files[3]->Status() == DiffFileStatus::Copied);
    utassert(files[4]->Hunks()[0].HiddenLinesBefore(nullptr) == 4);
    utassert(files[4]->Hunks()[1].HiddenLinesBefore(&files[4]->Hunks()[0]) ==
             13);
    utassert(files[0]->Hunks()[0].HiddenLinesBefore(nullptr) == 0);
    FreeFiles(files);

    DiffFix fix;
    const char* patch =
        "diff --git a/first.txt b/first.txt\n--- a/first.txt\n+++ "
        "b/first.txt\n@@ -1,3 +1,3 @@\n"
        " one\n-two\n+TWO\n three\ndiff --git a/second.txt b/second.txt\n--- "
        "a/second.txt\n+++ b/second.txt\n"
        "@@ -10 +10 @@\n-ten\n+TEN\n";
    utassert(fix.Load(patch));
    utassert(CodeRows(fix.state, 0) > 0);
    fix.state->SetFileCollapsed(StrL("first.txt"), true, &fix.cx);
    utassert(fix.state->IsFileCollapsed(StrL("first.txt")));
    utassert(CodeRows(fix.state, 0) == 0);
    utassert(fix.state->Rows()[0].kind == DiffRowKind::File);
    utassert(fix.state->Rows()[1].kind == DiffRowKind::File &&
             fix.state->Rows()[1].file == 1);
    int before = len(fix.state->emitted);
    fix.state->ToggleFileCollapsed(1, &fix.cx);
    utassert(fix.state->IsFileCollapsed(StrL("second.txt")));
    utassert(len(fix.state->emitted) == before + 1);
    utassert(fix.state->emitted[before].kind == DiffEventKind::FileCollapsed);
    fix.state->ScrollToLine(
        DiffLinePosition::New(StrL("first.txt"), DiffSide::Modified, 2),
        &fix.cx);
    utassert(!fix.state->IsFileCollapsed(StrL("first.txt")));
    int lineRow = fix.state->ScrollItem();
    utassert(lineRow > 0);
    fix.state->ScrollToFile(StrL("first.txt"), &fix.cx);
    // first.txt's header is the first row.
    utassert(fix.state->ScrollItem() == 0);

    DiffLineRange cross =
        DiffLineRange::New(StrL("first.txt"), DiffSide::Original, 1, 2)
            .WithEndSide(DiffSide::Modified);
    fix.state->SetSelectedLines(true, cross, &fix.cx);
    utassert(Same(fix.state->SelectedText(fix.a), "one\ntwo\nTWO\n"));
    fix.state->SetSelectedLines(
        true,
        DiffLineRange::New(StrL("first.txt"), DiffSide::Original, 2, 99)
            .WithEndSide(DiffSide::Modified),
        &fix.cx);
    utassert(fix.state->SelectedLines().start == 2);
    utassert(Same(fix.state->SelectedText(fix.a), "two\nTWO\nthree\n") ||
             Same(fix.state->SelectedText(fix.a), "two\nTWO\nthree"));

    StrBuilder body;
    body.Append(StrL("--- a/long.txt\n+++ b/long.txt\n@@ -1,60 +1,60 @@\n"));
    for (int line = 1; line <= 60; line++) {
        if (line == 30 || line == 60)
            body.Append(fmt("-%s%d\n+%s%d\n", StrL("line "), line,
                            StrL("changed "), line));
        else
            body.Append(fmt(" %s%d\n", StrL("line "), line));
    }
    DiffFix folds;
    utassert(folds.LoadStr(Str(body.els, len(body))));
    folds.state->SetContextLines(true, 2, &folds.cx);
    folds.state->WithExpansionLines(5);
    utassert(FoldCount(folds.state) == 2);
    utassert(FoldAt(folds.state, 0, 0, 27));
    utassert(FoldAt(folds.state, 1, 32, 57));
    folds.state->ExpandFold(0, 32, 57, DiffFoldExpansion::Down, &folds.cx);
    utassert(FoldAt(folds.state, 1, 37, 57));
    folds.state->ExpandFold(0, 37, 57, DiffFoldExpansion::Up, &folds.cx);
    utassert(FoldAt(folds.state, 1, 37, 52));
    folds.state->ExpandFold(0, 0, 27, DiffFoldExpansion::All, &folds.cx);
    utassert(FoldCount(folds.state) == 1 && FoldAt(folds.state, 0, 37, 52));
    folds.state->CollapseUnchanged(&folds.cx);
    utassert(FoldAt(folds.state, 0, 0, 27) && FoldAt(folds.state, 1, 32, 57));

    const char* one =
        "--- a/a.txt\n+++ b/a.txt\n@@ -1 +1 @@\n-let total = price;\n+let "
        "total = cost;\n";
    DiffFix words;
    utassert(words.Load(one));
    words.state->EnsurePresentation();
    int count = 0;
    utassert(words.state->FileAt(0)->InlineAt(DiffSide::Modified, 0, &count));
    utassert(count == 1);
    words.state->WithInlineUnit(false, DiffInlineUnit::Word);
    words.state->EnsurePresentation();
    utassert(words.state->FileAt(0)->InlineCount(DiffSide::Modified, 0) == 0);
    words.state->SetSelectedLines(
        true, DiffLineRange::New(StrL("a.txt"), DiffSide::Modified, 1, 1),
        &words.cx);
    int events = len(words.state->emitted);
    int scroll = words.state->ScrollItem();
    words.state->SetInlineUnit(false, DiffInlineUnit::Word, &words.cx);
    words.state->SetInlineUnit(true, DiffInlineUnit::Character, &words.cx);
    utassert(words.state->HasInlineUnit() &&
             words.state->InlineUnit() == DiffInlineUnit::Character);
    utassert(words.state->FileAt(0)->InlineCount(DiffSide::Modified, 0) > 0);
    words.state->SetInlineMaxLineLength(5, &words.cx);
    utassert(words.state->FileAt(0)->InlineCount(DiffSide::Modified, 0) == 0);
    words.state->SetInlineMaxLineLength(2048, &words.cx);
    words.state->SetInlineUnit(true, DiffInlineUnit::Word, &words.cx);
    utassert(words.state->FileAt(0)->InlineCount(DiffSide::Modified, 0) == 1);
    words.state->SetSyntaxMaxLineLength(4096, &words.cx);
    words.state->SetExpansionLines(5, &words.cx);
    words.state->SetMinCollapsedLines(4, &words.cx);
    utassert(words.state->HasSelectedLines() && words.state->SelectedLines()
                                                        .start == 1);
    utassert(words.state->ScrollItem() == scroll);
    utassert(words.state->InlineUnit() == DiffInlineUnit::Word);
    utassert(words.state->InlineMaxLineLength() == 2048);
    utassert(words.state->SyntaxMaxLineLength() == 4096);
    utassert(words.state->ExpansionLines() == 5);
    utassert(words.state->MinCollapsedLines() == 4);
    utassert(len(words.state->emitted) == events);
    words.state->SetInlineUnit(false, DiffInlineUnit::Word, &words.cx);
    utassert(!words.state->HasInlineUnit());
    utassert(words.state->FileCount() == 1);

    StrBuilder notes;
    for (int line = 1; line <= 40; line++) notes.Append(fmt("line %d\n", line));
    DiffFile* unchanged =
        DiffFile::Unchanged(StrL("notes.txt"), Str(notes.els, len(notes)));
    DiffFix plain;
    plain.state->WithMode(DiffMode::Split);
    plain.state->SetFiles(&unchanged, 1, &plain.cx);
    utassert(CodeRows(plain.state, 0) == 40);
    utassert(FoldCount(plain.state) == 0);
    plain.state->SetSelectedLines(
        true, DiffLineRange::New(StrL("notes.txt"), DiffSide::Modified, 2, 3),
        &plain.cx);
    utassert(Same(plain.state->SelectedText(plain.a), "line 2\nline 3\n"));

    const char* conflict =
        "start\n<<<<<<< HEAD\nours\n=======\ntheirs\n>>>>>>> feature\nmiddle\n"
        "<<<<<<< HEAD\na\n||||||| base\nb\n=======\nc\n>>>>>>> other\nend\n";
    DiffParseError error;
    DiffFile* merged =
        DiffFile::ParseConflicts(StrL("merge.txt"), Str(conflict), &error);
    utassert(merged);
    DiffFix merge;
    merge.state->WithMode(DiffMode::Split);
    merge.state->SetContextLines(false, 0, &merge.cx);
    merge.state->SetFiles(&merged, 1, &merge.cx);
    int heads = 0;
    for (int i = 0; i < merge.state->RowCount(); i++)
        if (merge.state->Rows()[i].kind == DiffRowKind::Conflict) heads++;
    utassert(heads == 5);
    utassert(CodeRows(merge.state, 0) == 8);
    Str resolved;
    utassert(!merge.state->ResolvedText(merge.a, StrL("merge.txt"), &resolved));
    merge.state->ResolveConflict(StrL("merge.txt"), 0, true,
                                 DiffConflictResolution::Incoming, &merge.cx);
    utassert(!merge.state->ResolvedText(merge.a, StrL("merge.txt"), &resolved));
    merge.state
        ->ChooseConflict(0, 1, true, DiffConflictResolution::Both, &merge.cx);
    utassert(merge.state->ResolvedText(merge.a, StrL("merge.txt"), &resolved));
    utassert(Same(resolved, "start\ntheirs\nmiddle\na\nc\nend\n"));
}

// diff.rs next_change_wraps_once_the_list_is_scrolled_to_its_end: once
// the last row sits in the viewport, next change wraps. It still walks
// forward before that, and previous change does not wrap.
static void NextChangeWrapsOnceTheListIsScrolledToItsEnd() {
    DiffFix fix;
    VecAppend(fix.state->changeRows, 10);
    VecAppend(fix.state->changeRows, 500);
    VecAppend(fix.state->changeRows, 990);
    fix.state->listScroll.itemsCount = 1000;
    fix.state->listScroll.contentSize = 20000;
    fix.state->listScroll.viewport = 400;

    fix.state->listScroll.offset = 200;
    fix.state->NextChange(&fix.cx);
    utassert(fix.state->scrollItem == 500);

    fix.state->listScroll.offset = 19600;
    fix.state->PreviousChange(&fix.cx);
    utassert(fix.state->scrollItem == 500);

    fix.state->NextChange(&fix.cx);
    utassert(fix.state->scrollItem == 10);
}

// A change that is on screen below the top row has to become the top row, or
// the next key finds the same change again.
static void NextChangeMovesPastAChangeAlreadyOnScreen() {
    DiffFix fix;
    VecAppend(fix.state->changeRows, 6);
    VecAppend(fix.state->changeRows, 14);
    VirtualListScrollHandle& h = fix.state->listScroll;
    h.itemsCount = 100;
    h.contentSize = 2400;
    h.viewport = 588;
    fix.state->NextChange(&fix.cx);
    utassert(fix.state->scrollItem == 6);
    VirtualListHandleLayout(&h, nullptr, 100, 24, 588);
    utassert(h.offset == 6 * 24);
    fix.state->NextChange(&fix.cx);
    utassert(fix.state->scrollItem == 14);
    VirtualListHandleLayout(&h, nullptr, 100, 24, 588);
    utassert(h.offset == 14 * 24);
    fix.state->PreviousChange(&fix.cx);
    utassert(fix.state->scrollItem == 6);
    VirtualListHandleLayout(&h, nullptr, 100, 24, 588);
    utassert(h.offset == 6 * 24);
}

// Runs belong to their line wherever it is, and a file of many lines doesn't
// take time for lines times lines: with that, this test takes minutes.
static void WordRunsOfALargeFileAreOnTheirLines() {
    StrBuilder patch;
    constexpr int kLines = 100000;
    patch.Append(
        StrL("--- a/big.txt\n+++ b/big.txt\n@@ -1,100000 +1,100000 @@\n"));
    for (int i = 0; i < kLines; i++) {
        if (i % 1000 == 500) {
            patch.Append(StrL("-same words before\n+same other before\n"));
        } else {
            patch.Append(StrL(" a line that doesn't change\n"));
        }
    }
    DiffFix fix;
    utassert(fix.LoadStr(Str(patch.els, len(patch))));
    DiffFile* file = fix.state->FileAt(0);
    utassert(file->LinesCount(DiffSide::Original) == kLines);
    int withRuns = 0;
    for (int i = 0; i < kLines; i++) {
        int count = file->InlineCount(DiffSide::Modified, i);
        utassert((count > 0) == (i % 1000 == 500));
        withRuns += count > 0 ? 1 : 0;
        utassert((file->InlineCount(DiffSide::Original, i) > 0) ==
                 (i % 1000 == 500));
    }
    utassert(withRuns == kLines / 1000);
    int count = 0;
    const DiffRun* runs = file->InlineAt(DiffSide::Modified, 500, &count);
    utassert(runs && count > 0);
    utassert(runs[0].start == 5);
    // a line over the limit has no runs, and the others keep theirs
    fix.state->SetInlineMaxLineLength(5, &fix.cx);
    utassert(fix.state->FileAt(0)->InlineCount(DiffSide::Modified, 500) == 0);
}

struct DiffBoxView {
    Entity<DiffState> state;
    bool loaded = false;

    static El* Render(DiffBoxView* self, Ctx* cx) {
        if (!self->loaded) {
            self->state = EntityNew<DiffState>(cx->app);
            DiffState* st = self->state.Get(cx);
            st->Bind(cx->app, self->state);
            const char* patch =
                "--- a/src/retry.rs\n"
                "+++ b/src/retry.rs\n"
                "@@ -1 +1 @@\n"
                "-old\n"
                "+new\n";
            Vec<DiffFile*> files;
            DiffParseError error = {};
            if (DiffFile::Parse(Str(patch), &files, &error)) {
                st->SetFiles(files.els, len(files), cx);
            }
            self->loaded = true;
        }
        return Diff::New(cx, self->state)->IntoEl()->H(320);
    }
};

// scroll_tests.rs text_size_and_font_family_replace_the_theme_monospace_font.
// The unset row stays 24px. A caller's text size is the row's height
// times 1.6, and a font family replaces the mono face.
struct DiffFontView {
    Entity<DiffState> state;
    float textSize = 0;
    const char* family = nullptr;
    bool loaded = false;

    static El* Render(DiffFontView* self, Ctx* cx) {
        if (!self->loaded) {
            self->state = EntityNew<DiffState>(cx->app);
            DiffState* st = self->state.Get(cx);
            st->Bind(cx->app, self->state);
            const char* patch =
                "--- a/src/retry.rs\n"
                "+++ b/src/retry.rs\n"
                "@@ -1 +1 @@\n"
                "-old\n"
                "+new\n";
            Vec<DiffFile*> files;
            DiffParseError error = {};
            if (DiffFile::Parse(Str(patch), &files, &error)) {
                st->SetFiles(files.els, len(files), cx);
            }
            self->loaded = true;
        }
        Diff* diff = Diff::New(cx, self->state);
        if (self->textSize > 0.f) {
            diff->TextSize(self->textSize);
        }
        if (self->family) {
            diff->FontFamily(Str(self->family));
        }
        return diff->IntoEl()->H(320);
    }
};

static void TextSizeAndFontFamilyReplaceTheThemeMonospaceFont() {
    App* app = TestAppNew();
    Init(app);
    Entity<DiffFontView> view = EntityNew<DiffFontView>(app);
    Window* win = TestWindowOpen(app, view, 480, 320);
    TestDraw(win);
    DiffFontView* self = view.Get(app);
    DiffState* st = self ? self->state.Get(app) : nullptr;
    Bounds line = {};
    utassert(st && DiffRunBounds(win, DiffSide::Modified, 0, &line));
    utassertnear(line.h, 24.f);
    utassert(FontFamilyOf((uint16_t)st->codeFontWord) == 0);
    self->textSize = 30.f;
    self->family = "Prose Sans";
    TestDraw(win);
    utassert(DiffRunBounds(win, DiffSide::Modified, 0, &line));
    utassertnear(line.h, 48.f);
    utassert(FontFamilyOf((uint16_t)st->codeFontWord) ==
             FontFamilyIntern(StrL("Prose Sans")));
    TestAppFree(app);
}

static DiffFile* OneDiffFile(const char* patch) {
    Vec<DiffFile*> files;
    DiffParseError error = {};
    utassert(DiffFile::Parse(Str(patch), &files, &error));
    utassert(len(files) == 1);
    return len(files) == 1 ? files[0] : nullptr;
}

// header_tests.rs a_file_without_rows_hides_its_change_statistics.
// The file list builds its rows while painting, so the header shows the
// string ChangeStatistics returns for that file.
static void AFileWithoutRowsHidesItsChangeStatistics() {
    DiffFile* metadata = OneDiffFile(
        "diff --git a/mode.txt b/mode.txt\nold mode 100644\nnew mode 100755\n");
    utassert(metadata && !metadata->ChangeStatistics().s);
    delete metadata;
    DiffFile* binary = OneDiffFile(
        "diff --git a/image.png b/image.png\n"
        "Binary files a/image.png and b/image.png differ\n");
    utassert(binary && binary->IsBinary() && !binary->ChangeStatistics().s);
    delete binary;
    DiffFile* changed = OneDiffFile(
        "--- a/file.txt\n+++ b/file.txt\n@@ -1 +1 @@\n-old\n+new\n");
    utassert(changed && StrEq(changed->ChangeStatistics(), StrL("+1 −1")));
    delete changed;
}

// header_tests.rs a_file_notice_can_replace_the_default_message.
struct NoticeSeen {
    int calls = 0;
    bool mode = true;
};

struct NoticeHost {
    El* (*notice)(Ctx*, const DiffFile*, void*) = nullptr;
    NoticeSeen* seen = nullptr;
    Entity<DiffState> state = {};
    bool loaded = false;

    static El* Render(NoticeHost* self, Ctx* cx) {
        if (!self->loaded) {
            self->state = EntityNew<DiffState>(cx->app);
            DiffState* st = self->state.Get(cx);
            st->Bind(cx->app, self->state);
            const char* patch =
                "diff --git a/mode.txt b/mode.txt\n"
                "old mode 100644\n"
                "new mode 100755\n";
            Vec<DiffFile*> files;
            DiffParseError error = {};
            if (DiffFile::Parse(Str(patch), &files, &error)) {
                st->SetFiles(files.els, len(files), cx);
            }
            self->loaded = true;
        }
        return Div(cx->a)->W(600)->H(400)->Child(
            Diff::New(cx, self->state)
                ->Notice(self->notice, self->seen)
                ->IntoEl());
    }
};

static El* ReplaceNotice(Ctx* cx, const DiffFile* file, void* user) {
    NoticeSeen* seen = (NoticeSeen*)user;
    seen->calls++;
    if (!file || !StrEndsWith(file->Path(), "mode.txt")) seen->mode = false;
    Str message = StrL("Too large to show here");
    return Div(cx->a)
        ->Role(AccessibilityRole::Label)
        ->AriaLabel(message)
        ->Child(TextEl(cx->a, message));
}

static El* KeepNotice(Ctx*, const DiffFile*, void* user) {
    ((NoticeSeen*)user)->calls++;
    return nullptr;
}

static bool AccessibilityHasLabel(Window* win, Str text) {
    for (const AccessibilityNode& node : win->accessibility) {
        if (StrEq(node.info.label, text)) return true;
    }
    return false;
}

static void AFileNoticeCanReplaceTheDefaultMessage() {
    App* app = TestAppNew();
    Init(app);
    NoticeSeen seen;
    auto host = EntityNew<NoticeHost>(app);
    NoticeHost* view = host.Get(app);
    view->notice = &ReplaceNotice;
    view->seen = &seen;
    Window* win = TestWindowOpen(app, host, 600, 400);
    for (int i = 0; i < 2; i++) TestDraw(win);
    Str custom = StrL("Too large to show here");
    Str fallback = Tr("Diff.NoTextChanges");
    utassert(seen.calls > 0 && seen.mode);
    utassert(AccessibilityHasLabel(win, custom));
    utassert(!AccessibilityHasLabel(win, fallback));
    TestAppFree(app);

    app = TestAppNew();
    Init(app);
    fallback = Tr("Diff.NoTextChanges");
    NoticeSeen kept;
    host = EntityNew<NoticeHost>(app);
    view = host.Get(app);
    view->notice = &KeepNotice;
    view->seen = &kept;
    win = TestWindowOpen(app, host, 600, 400);
    for (int i = 0; i < 2; i++) TestDraw(win);
    utassert(kept.calls > 0);
    utassert(AccessibilityHasLabel(win, fallback));
    TestAppFree(app);
}

// The list is height 100% of the diff. A parent that is only as tall as
// that percentage collapses it, so a 320px diff reported a 0 viewport and
// painted no rows.
static void TestDiffListFillsItsHeight() {
    App* app = TestAppNew();
    Init(app);
    Entity<DiffBoxView> view = EntityNew<DiffBoxView>(app);
    Window* win = TestWindowOpen(app, view, 480, 400);
    TestDraw(win);
    DiffBoxView* self = view.Get(app);
    DiffState* st = self ? self->state.Get(app) : nullptr;
    utassert(st && st->listScroll.viewport > 100.f);
    TestAppFree(app);
}

struct WideSplitView {
    Entity<DiffState> state;
    DiffGutterMarker markers[2];
    Bounds gutters[2];
    Bounds header;
    DiffAnnotation annotation;
    Bounds card;
    bool alwaysShowHorizontalScrollbar = false;

    static El* Annotation(Ctx* cx, const DiffAnnotation*, void* data) {
        auto* self = (WideSplitView*)data;
        return Div(cx->a)->W(80)->H(20)->BoundsOut(&self->card);
    }

    static El* Header(Ctx* cx, const DiffFile*, void* data) {
        auto* self = (WideSplitView*)data;
        return Div(cx->a)->W(50)->H(12)->BoundsOut(&self->header);
    }

    static El* Marker(Ctx* cx, const DiffGutterMarker* marker, void* data) {
        auto* self = (WideSplitView*)data;
        int side = marker->Position().side == DiffSide::Original ? 0 : 1;
        El* box = Div(cx->a)->W(12)->H(12);
        box->prePaint = [](PaintCtx*, El* el, void* result) {
            *(Bounds*)result = el->Bounds();
        };
        box->customUser = &self->gutters[side];
        return box;
    }

    static El* Render(WideSplitView* self, Ctx* cx) {
        Diff* diff = Diff::New(cx, self->state);
        if (self->alwaysShowHorizontalScrollbar) {
            diff->HorizontalScrollbarMode(ScrollbarMode::Always);
        }
        return diff->GutterMarkers(self->markers, 2)
            ->RenderGutterMarker(&Marker, self)
            ->RenderHeader(&Header, self)
            ->Annotations(&self->annotation,
                          self->annotation.hasPosition ? 1 : 0)
            ->RenderAnnotation(&Annotation, self)
            ->IntoEl();
    }
};

static Entity<WideSplitView> LongLineDiff(App* app, DiffMode mode) {
    auto view = EntityNew<WideSplitView>(app);
    auto* self = view.Get(app);
    self->state = EntityNew<DiffState>(app);
    auto* state = self->state.Get(app);
    state->Bind(app, self->state);
    char line[1001];
    memset(line, 'w', sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    Vec<DiffFile*> files;
    DiffParseError error = {};
    TempStr patch =
        fmt("--- a/long.txt\n+++ b/long.txt\n@@ -1 +1 @@\n-%s\n+short\n",
            Str(line));
    utassert(DiffFile::Parse(patch, &files, &error));
    state->SetFiles(files.els, len(files), nullptr);
    VecReset(files);
    state->WithMode(mode);
    self->markers[0] = DiffGutterMarker::New(
        StrL("original"),
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Original, 1));
    self->markers[1] = DiffGutterMarker::New(
        StrL("modified"),
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 1));

    return view;
}

static void DiffWidthCandidatesUseDisplayCells() {
    utassert(DiffDisplayCells(StrL("abc\r\ndef")) == 7);
    utassert(DiffDisplayCells(StrL("漢字とｅ")) == 8);
    utassert(DiffDisplayCells(StrL("Cafe\xCC\x81")) == 4);
    utassert(DiffDisplayCells(StrL("ｶﾀｶﾅ")) == 4);
    utassert(DiffDisplayCells(StrL("👩‍💻 🇵🇱 ❤️")) == 8);
    utassert(DiffDisplayCells(StrL("لا")) == 1);
}

static void PaintedDiffLineGrowsTheHorizontalRange() {
    for (DiffMode mode : {DiffMode::Unified, DiffMode::Split}) {
        App* app = TestAppNew();
        Init(app);
        auto view = LongLineDiff(app, mode);
        auto* state = view.Get(app)->state.Get(app);
        Window* win = TestWindowOpen(app, view, 400, 200, 1);
        TestDraw(win);
        float width = state->horizontalCodeWidth;
        utassert(width > 400);
        // Model a wide line that was outside the initial eight candidates.
        state->horizontalCodeWidth = 1;
        TestDraw(win);
        utassertnear(state->horizontalCodeWidth, width);
        TestDraw(win);
        TestSimulateScrollWheel(win, {100, 48}, {-200, 0});
        utassert(state->horizontalScrollX > 0);
        TestAppFree(app);
    }
}

static void ReplacingFilesResetsHorizontalScroll() {
    App* app = TestAppNew();
    Init(app);
    auto view = LongLineDiff(app, DiffMode::Split);
    auto* state = view.Get(app)->state.Get(app);
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    TestDraw(win);
    TestSimulateScrollWheel(win, {100, 48}, {-200, 0});
    utassert(state->horizontalScrollX > 0);

    char line[1001];
    memset(line, 'x', sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    Vec<DiffFile*> replacement;
    utassert(
        DiffFile::Parse(fmt("--- a/replacement.txt\n+++ b/replacement.txt\n"
                            "@@ -1 +1 @@\n-old\n+%s\n",
                            Str(line)),
                        &replacement, nullptr));
    Ctx cx{app, win, win->frameArena, view.Get(app)->state.id};
    state->SetFiles(replacement.els, len(replacement), &cx);
    utassertnear(state->horizontalScrollX, 0.f);
    TestDraw(win);
    utassert(state->horizontalScrollMax > 200.f);
    utassertnear(state->horizontalScrollX, 0.f);
    TestAppFree(app);
}

// diff/scroll_tests.rs
// an_always_shown_split_scrollbar_takes_a_press_without_a_hover.
static void AnAlwaysShownSplitScrollbarTakesAPressWithoutAHover() {
    App* app = TestAppNew();
    Init(app);
    auto view = LongLineDiff(app, DiffMode::Split);
    auto* self = view.Get(app);
    self->alwaysShowHorizontalScrollbar = true;
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    for (int i = 0; i < 3; i++) {
        TestDraw(win);
    }
    auto* state = self->state.Get(app);
    utassert(state->horizontalScrollX == 0);
    TestSimulateClick(win, {380, 195});
    utassert(state->horizontalScrollX > 0);
    TestAppFree(app);
}

// diff/scroll_tests.rs split_columns_keep_half_the_viewport_beside_a_long_line.
static void SplitColumnsKeepTheirGuttersWhileCodeScrolls() {
    App* app = TestAppNew();
    Init(app);
    auto view = LongLineDiff(app, DiffMode::Split);
    auto* self = view.Get(app);
    auto* state = self->state.Get(app);
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    TestDraw(win);
    Bounds a = self->gutters[0], b = self->gutters[1];
    utassert(a.w > 0 && b.w > 0);
    utassert(a.x >= 0 && a.x < 200);
    utassert(b.x >= 200 && b.x < 400);
    TestSimulateScrollWheel(win, Point{100, 48}, Point{-200, 0});
    TestDraw(win);
    utassert(state->horizontalScrollX > 0);
    utassertnear(self->gutters[0].x, a.x);
    utassertnear(self->gutters[1].x, b.x);
    TestAppFree(app);
}

// diff/scroll_tests.rs
// file_headers_stay_in_the_viewport_under_horizontal_scrolling.
static void TheFileHeaderStaysInsideTheScrollingViewport() {
    for (DiffMode mode : {DiffMode::Unified, DiffMode::Split}) {
        App* app = TestAppNew();
        Init(app);
        auto view = LongLineDiff(app, mode);
        auto* self = view.Get(app);
        Window* win = TestWindowOpen(app, view, 400, 200, 1);
        TestDraw(win);
        Bounds before = self->header;
        utassert(before.w > 0.f && before.x >= 0 && before.Right() <= 400.f);
        TestSimulateScrollWheel(win, {100, 48}, {-200, 0});
        TestDraw(win);
        utassert(self->state.Get(app)->horizontalScrollX > 0.f);
        utassertnear(self->header.x, before.x);
        utassertnear(self->header.w, before.w);
        TestAppFree(app);
    }
}

static void UnifiedAnnotationsStayInTheViewportWhileCodeScrolls() {
    App* app = TestAppNew();
    Init(app);
    auto view = LongLineDiff(app, DiffMode::Unified);
    auto* self = view.Get(app);
    self->annotation = DiffAnnotation::Line(
        StrL("comment"),
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Original, 1));
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    TestDraw(win);
    Bounds before = self->card;
    utassert(before.w > 0.f && before.x >= 0.f && before.Right() <= 400.f);
    TestSimulateScrollWheel(win, {100, 48}, {-200, 0});
    TestDraw(win);
    utassert(self->state.Get(app)->horizontalScrollX > 0);
    utassertnear(self->card.x, before.x);
    utassertnear(self->card.w, before.w);
    TestAppFree(app);
}

// diff/scroll_tests.rs. A 300-line patch, every line changed, in a 400×200
// window. The scroll extent is the whole patch, not the rows painted so far.
struct LongDiffView {
    Entity<DiffState> state;
    bool loaded = false;
    bool softWrap = false;
    bool sticky = true;
    bool twoFiles = false;

    static El* Render(LongDiffView* self, Ctx* cx) {
        if (!self->loaded) {
            self->state = EntityNew<DiffState>(cx->app);
            DiffState* st = self->state.Get(cx);
            st->Bind(cx->app, self->state);
            StrBuilder patch;
            Str tail = self->softWrap || self->twoFiles
                           ? StrL(
                                 " a long line that wraps in the column"
                                 " a long line that wraps in the column"
                                 " a long line that wraps in the column")
                           : StrL("");
            const Str paths[2] = {StrL("long.txt"), StrL("second.txt")};
            for (int file = 0; file < (self->twoFiles ? 2 : 1); file++) {
                patch.Append(
                    fmt("--- a/%s\n+++ b/%s\n", paths[file], paths[file]));
                patch.Append(StrL("@@ -1,300 +1,300 @@\n"));
                for (int line = 0; line < 300; line++) {
                    patch.Append(
                        fmt("-old %d%s\n+new %d%s\n", line, tail, line, tail));
                }
            }
            Vec<DiffFile*> files;
            DiffParseError error = {};
            if (DiffFile::Parse(Str(patch.els, len(patch)), &files, &error)) {
                st->SetFiles(files.els, len(files), cx);
            }
            self->loaded = true;
        }
        return Diff::New(cx, self->state)
            ->SoftWrap(self->softWrap)
            ->StickyHeader(self->sticky)
            ->IntoEl()
            ->SizeFull();
    }
};

static void OpenLongDiff(App** appOut, Window** winOut, DiffState** stateOut,
                         bool softWrap = false, bool sticky = true,
                         bool twoFiles = false) {
    App* app = TestAppNew();
    Init(app);
    Entity<LongDiffView> view = EntityNew<LongDiffView>(app);
    view.Get(app)->softWrap = softWrap;
    view.Get(app)->sticky = sticky;
    view.Get(app)->twoFiles = twoFiles;
    Window* win = TestWindowOpen(app, view, 400, 200);
    for (int i = 0; i < 3; i++) TestDraw(win);
    LongDiffView* self = view.Get(app);
    *appOut = app;
    *winOut = win;
    *stateOut = self ? self->state.Get(app) : nullptr;
}

// Rust scroll_to_line and scroll_to_file align to the viewport start.
static void ExplicitDiffJumpsAlignVisibleTargets() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state, false, false);
    state->SetMode(DiffMode::Split, nullptr);
    TestDraw(win);
    TestFocus(win, state->focus);
    TestSimulateKeystrokes(win, "shift-down");
    TestDraw(win);
    utassert(state->HasSelectedLines());
    utassert(TestNear(state->listScroll.offset, 0.f));

    auto line = DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 2);
    state->ScrollToLine(line, nullptr);
    float lineTop = state->ScrollItem() * 24.f;
    utassert(lineTop > 0.f && lineTop + 24.f <= state->listScroll.viewport);
    TestDraw(win);
    utassert(TestNear(state->listScroll.offset, lineTop));

    Vec<DiffFile*> longFiles = state->TakeFiles();
    Vec<DiffFile*> files;
    bool parsed = DiffFile::Parse(
        StrL("--- a/first.txt\n+++ b/first.txt\n@@ -1 +1 @@\n-old\n+new\n"),
        &files, nullptr);
    utassert(parsed && len(longFiles) == 1);
    if (parsed && len(longFiles) == 1) {
        VecAppend(files, longFiles[0]);
        state->SetFiles(files.els, len(files), nullptr);
        TestDraw(win);
        utassert(TestNear(state->listScroll.offset, 0.f));
        state->ScrollToFile(StrL("long.txt"), nullptr);
        float headerTop = state->ScrollItem() * 24.f;
        utassert(headerTop > 0.f && headerTop + 24.f <= state->listScroll
                                                            .viewport);
        TestDraw(win);
        utassert(TestNear(state->listScroll.offset, headerTop));
    } else {
        for (int i = 0; i < len(files); i++) delete files[i];
        for (int i = 0; i < len(longFiles); i++) delete longFiles[i];
    }
    TestAppFree(app);
}

static void TheWholePatchKeepsItsHeightAfterTheFirstLayout() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* st = nullptr;
    OpenLongDiff(&app, &win, &st);
    utassert(st && st->listScroll.viewport > 0.f);
    if (st) {
        float max = st->listScroll.contentSize - st->listScroll.viewport;
        utassert(max > st->listScroll.viewport * 10.f);
    }
    TestAppFree(app);
}

// Rust's DiffState::rebuild splices the changed middle of the row list.
static void DisclosureKeepsUnchangedWrappedMeasurements() {
    struct View {
        Entity<DiffState> diff;
        static El* Render(View* self, Ctx* cx) {
            return Diff::New(cx, self->diff)
                ->SoftWrap(true)
                ->StickyHeader(false)
                ->IntoEl();
        }
    };
    App* app = TestAppNew();
    Init(app);
    auto view = EntityNew<View>(app);
    auto* host = view.Get(app);
    host->diff = EntityNew<DiffState>(app);
    auto* state = host->diff.Get(app);
    state->Bind(app, host->diff);
    state->WithMode(DiffMode::Unified);
    StrBuilder line;
    for (int i = 0; i < 100; i++) line.Append(StrL("wrapped "));
    Vec<DiffFile*> files;
    utassert(DiffFile::Parse(
        fmt("diff --git a/first.txt b/first.txt\n"
            "--- a/first.txt\n+++ b/first.txt\n@@ -1 +1 @@\n-old\n+new\n"
            "diff --git a/second.txt b/second.txt\n"
            "--- a/second.txt\n+++ b/second.txt\n@@ -1 +1 @@\n-old\n+%s\n",
            Str(line.els, len(line))),
        &files, nullptr));
    state->SetFiles(files.els, len(files), nullptr);
    Window* win = TestWindowOpen(app, view, 360, 180);
    Ctx cx{app, win, win->frameArena, host->diff.id};
    auto target =
        DiffLinePosition::New(StrL("second.txt"), DiffSide::Modified, 1);
    state->ScrollToLine(target, &cx);
    for (int i = 0; i < 3; i++) TestDraw(win);
    int row = state->ScrollItem();
    bool measured = row < len(state->rowHeights) &&
                    state->rowHeights[row] > 24 && !state->rowNeedsMeasure[row];
    utassert(measured);
    if (measured) {
        float height = state->rowHeights[row];
        state->SetFileCollapsed(StrL("first.txt"), true, &cx);
        int shifted = state->ScrollItem();
        utassert(shifted < row && shifted < len(state->rowHeights) &&
                 state->rowHeights[shifted] == height &&
                 !state->rowNeedsMeasure[shifted]);
        state->SetFileCollapsed(StrL("first.txt"), false, &cx);
        utassert(state->ScrollItem() == row && row < len(state->rowHeights) &&
                 state->rowHeights[row] == height &&
                 !state->rowNeedsMeasure[row]);
        state->SetMode(DiffMode::Split, &cx);
        utassert(!len(state->rowHeights) && !len(state->rowNeedsMeasure));
    }
    TestAppFree(app);
}

static void TheWheelScrollsPastTheRowsRenderedSoFar() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* st = nullptr;
    OpenLongDiff(&app, &win, &st);
    utassert(st && st->listScroll.itemsCount > 0);
    for (int i = 0; i < 50; i++) {
        TestSimulateScrollWheel(win, Point{100, 120}, Point{0, -40});
    }
    if (st && st->listScroll.itemsCount > 0) {
        float row = st->listScroll.contentSize / (float)st->listScroll
                                                     .itemsCount;
        int top = row > 0 ? (int)(st->listScroll.offset / row) : 0;
        utassert(top > 40);
    }
    TestAppFree(app);
}

// diff/scroll_tests.rs the_top_visible_line_skips_the_rows_without_the_side.
static void TopVisibleLineSkipsRowsWithoutItsSide() {
    DiffLinePosition position;
    DiffState unlaid;
    utassert(!unlaid.TopVisibleLine(DiffSide::Original, &position));

    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state);
    Str path = StrL("long.txt");
    utassert(state->TopVisibleLine(DiffSide::Original, &position));
    utassert(StrEq(position.path, path) && position.line == 1 &&
             position.side == DiffSide::Original);
    utassert(!state->TopVisibleLine(DiffSide::Modified, &position));

    state->ScrollToLine(DiffLinePosition::New(path, DiffSide::Modified, 150),
                        nullptr);
    for (int i = 0; i < 3; i++) TestDraw(win);
    utassert(state->TopVisibleLine(DiffSide::Modified, &position));
    utassert(StrEq(position.path, path) && position.line >= 146 &&
             position.line <= 150 && position.side == DiffSide::Modified);
    utassert(state->TopVisibleLine(DiffSide::Original, &position));
    utassert(StrEq(position.path, path) && position.line == 300 &&
             position.side == DiffSide::Original);
    TestAppFree(app);
}

struct DiffWheelObserver {
    Entity<DiffState> diff;
    int scrolls = 0;
    size_t top = 0;

    static void OnEvent(DiffWheelObserver* self, Ctx* cx, const DiffEvent* ev) {
        if (ev->kind != DiffEventKind::Scrolled) return;
        self->scrolls++;
        const DiffState* state = self->diff.Get(cx);
        DiffLinePosition position;
        if (state && state->TopVisibleLine(DiffSide::Original, &position)) {
            self->top = position.line;
        }
    }
};

// diff/scroll_tests.rs a_wheel_scroll_emits_scrolled.
static void AWheelScrollEmitsScrolled() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state);
    auto entity = EntityNewState<DiffWheelObserver>(app);
    auto* observer = entity.Get(app);
    observer->diff = state->self;
    SubscribeTo(app, state->self, entity, &DiffWheelObserver::OnEvent);
    for (int i = 0; i < 50; i++) {
        TestSimulateScrollWheel(win, {100, 120}, {0, -40});
        TestDraw(win);
    }
    utassert(observer->scrolls == 50 && observer->top > 40);
    TestAppFree(app);
}

// diff/scroll_tests.rs pinned_file_follows_the_viewport_top.
static void PinnedFileFollowsTheViewportTop() {
    DiffState state;
    for (int file : {0, 0, 0, 1, 1}) {
        int row = len(state.rows);
        DiffRow item;
        item.file = file;
        item.kind =
            row == 0 || row == 3 ? DiffRowKind::File : DiffRowKind::Code;
        VecAppend(state.rows, item);
        if (item.kind == DiffRowKind::File) VecAppend(state.headerRows, row);
    }
    utassert(DiffPinnedFile(&state, 0, 0.f) == -1);
    utassert(DiffPinnedFile(&state, 0, 4.f) == 0);
    utassert(DiffPinnedFile(&state, 2, 0.f) == 0);
    utassert(DiffPinnedFile(&state, 3, 0.f) == -1);
    utassert(DiffPinnedFile(&state, 3, 2.f) == 1);
    utassert(DiffPinnedFile(&state, 9, 0.f) == -1);
}

// diff/scroll_tests.rs a_revealed_line_lands_below_the_pinned_header.
static void ARevealedLineLandsBelowThePinnedHeader() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state);
    Str path = StrL("long.txt");
    for (int line : {150, 180}) {
        state->ScrollToLine(
            DiffLinePosition::New(path, DiffSide::Modified, line), nullptr);
        for (int i = 0; i < 3; i++) TestDraw(win);
        Bounds run;
        utassert(DiffRunBounds(win, DiffSide::Modified, line - 1, &run));
        float gap = run.y - state->selectionViewport.y;
        utassert(gap >= run.h && gap >= state->pinnedBarHeight);
        utassert(state->pinnedBarHeight > 0.f);
    }
    TestAppFree(app);
}

// A tall note under line 149 and one of the usual kind under line 150.
struct AnnotatedDiffHost {
    Entity<DiffState> state;
    bool loaded = false;
    bool softWrap = false;
    DiffAnnotation notes[2];

    static El* Note(Ctx* cx, const DiffAnnotation* annotation, void*) {
        float height = StrEq(annotation->Id(), StrL("tall")) ? 1500.f : 40.f;
        return Div(cx->a)->H(height);
    }

    static El* Render(AnnotatedDiffHost* self, Ctx* cx) {
        if (!self->loaded) {
            self->state = EntityNew<DiffState>(cx->app);
            DiffState* st = self->state.Get(cx);
            st->Bind(cx->app, self->state);
            StrBuilder patch;
            patch.Append(StrL("--- a/long.txt\n+++ b/long.txt\n"));
            patch.Append(StrL("@@ -1,300 +1,300 @@\n"));
            for (int line = 0; line < 300; line++) {
                patch.Append(fmt("-old %d\n+new %d\n", line, line));
            }
            Vec<DiffFile*> files;
            DiffParseError error = {};
            if (DiffFile::Parse(Str(patch.els, len(patch)), &files, &error)) {
                st->SetFiles(files.els, len(files), cx);
            }
            self->notes[0] = DiffAnnotation::Line(
                StrL("tall"), DiffLinePosition::New(StrL("long.txt"),
                                                    DiffSide::Modified, 149));
            self->notes[1] = DiffAnnotation::Line(
                StrL("short"), DiffLinePosition::New(StrL("long.txt"),
                                                     DiffSide::Modified, 150));
            self->loaded = true;
        }
        return Div(cx->a)->W(400)->H(200)->Child(
            Diff::New(cx, self->state)
                ->SoftWrap(self->softWrap)
                ->Annotations(self->notes, 2)
                ->RenderAnnotation(&AnnotatedDiffHost::Note, self)
                ->IntoEl()
                ->SizeFull());
    }
};

static void OpenAnnotatedDiff(App** appOut, Window** winOut,
                              DiffState** stateOut,
                              Entity<AnnotatedDiffHost>* viewOut) {
    App* app = TestAppNew();
    Init(app);
    Entity<AnnotatedDiffHost> view = EntityNew<AnnotatedDiffHost>(app);
    Window* win = TestWindowOpen(app, view, 400, 200);
    for (int i = 0; i < 3; i++) TestDraw(win);
    AnnotatedDiffHost* self = view.Get(app);
    *appOut = app;
    *winOut = win;
    *stateOut = self ? self->state.Get(app) : nullptr;
    *viewOut = view;
}

// Draws three frames, in each of which line 150 and its annotation are in
// view, at one place clear of the pinned header.
static void AssertLineStaysClear(Window* win, DiffState* state) {
    float places[3] = {};
    for (int i = 0; i < 3; i++) {
        TestDraw(win);
        Bounds run;
        utassert(DiffRunBounds(win, DiffSide::Modified, 149, &run));
        int row = state->ScrollItem();
        float rowH = row >= 0 && row < len(state->rowHeights)
                         ? state->rowHeights[row]
                         : run.h;
        utassert(rowH > 40.f);
        utassert(run.y + rowH <= state->selectionViewport.Bottom() + 0.5f);
        places[i] = run.y - state->selectionViewport.y;
    }
    utassert(state->pinnedBarHeight > 0.f);
    utassert(places[0] >= state->pinnedBarHeight - 0.5f);
    utassert(fabsf(places[1] - places[0]) < 1.f);
    utassert(fabsf(places[2] - places[0]) < 1.f);
}

// diff/scroll_tests.rs
// a_line_is_revealed_below_a_tall_annotation_not_drawn_yet.
static void ALineIsRevealedBelowATallAnnotationNotDrawnYet() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    Entity<AnnotatedDiffHost> view;
    OpenAnnotatedDiff(&app, &win, &state, &view);
    state->ScrollToLine(
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 150),
        nullptr);
    AssertLineStaysClear(win, state);
    TestAppFree(app);
}

// A host whose DiffState is built before the window, so a line can be
// revealed before the first frame.
struct RevealBeforeFrameHost {
    Entity<DiffState> state;
    bool softWrap = false;
    DiffAnnotation notes[2];

    static El* Note(Ctx* cx, const DiffAnnotation* annotation, void*) {
        float height = StrEq(annotation->Id(), StrL("tall")) ? 1500.f : 40.f;
        return Div(cx->a)->H(height);
    }

    static El* Render(RevealBeforeFrameHost* self, Ctx* cx) {
        return Div(cx->a)->W(400)->H(200)->Child(
            Diff::New(cx, self->state)
                ->SoftWrap(self->softWrap)
                ->Annotations(self->notes, 2)
                ->RenderAnnotation(&RevealBeforeFrameHost::Note, self)
                ->IntoEl()
                ->SizeFull());
    }
};

static void LoadRevealPatch(DiffState* state, int lines) {
    StrBuilder patch;
    patch.Append(StrL("--- a/long.txt\n+++ b/long.txt\n"));
    patch.Append(fmt("@@ -1,%d +1,%d @@\n", lines, lines));
    for (int line = 0; line < lines; line++) {
        patch.Append(fmt("-old %d\n+new %d\n", line, line));
    }
    Vec<DiffFile*> files;
    DiffParseError error = {};
    utassert(DiffFile::Parse(Str(patch.els, len(patch)), &files, &error));
    state->SetFiles(files.els, len(files), nullptr);
    VecReset(files);
}

static void OpenRevealBeforeFrame(App** appOut, Window** winOut,
                                  DiffState** stateOut, int lines,
                                  DiffMode mode, bool softWrap, int line,
                                  bool beforeFirstFrame) {
    App* app = TestAppNew();
    Init(app);
    Entity<RevealBeforeFrameHost> view = EntityNew<RevealBeforeFrameHost>(app);
    RevealBeforeFrameHost* host = view.Get(app);
    host->state = EntityNew<DiffState>(app);
    host->softWrap = softWrap;
    host->notes[0] = DiffAnnotation::Line(
        StrL("tall"),
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 149));
    host->notes[1] = DiffAnnotation::Line(
        StrL("short"),
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 150));
    DiffState* state = host->state.Get(app);
    state->Bind(app, host->state);
    LoadRevealPatch(state, lines);
    state->SetMode(mode, nullptr);
    auto position =
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, line);
    if (beforeFirstFrame) state->ScrollToLine(position, nullptr);
    Window* win = TestWindowOpen(app, view, 400, 200);
    *appOut = app;
    *winOut = win;
    *stateOut = state;
}

// The row that shows modified line `line`, 1-based as DiffLinePosition is.
static int DiffModifiedRow(const DiffState* state, int line) {
    int ix = line - 1;
    for (int i = 0; i < len(state->rows); i++) {
        if (state->rows[i].modified == ix) return i;
    }
    return -1;
}

// The row's top and bottom relative to the list viewport, as Rust's
// bounds_for_item. The text run sits inside the row, centered when the
// line does not wrap.
static bool DiffRowViewportPlace(const DiffState* state, int line, float* gap,
                                 float* bottom) {
    int row = DiffModifiedRow(state, line);
    if (row < 0 || len(state->rowHeights) != len(state->rows)) return false;
    float origin =
        VirtualListItemOrigin(state->rowHeights.els, len(state->rows), row);
    float top = origin - state->listScroll.offset;
    if (gap) *gap = top;
    if (bottom) *bottom = top + state->rowHeights[row];
    return true;
}

// diff/scroll_tests.rs
// a_line_revealed_before_the_first_frame_lands_below_the_pinned_header.
static void ALineRevealedBeforeTheFirstFrameLandsBelowThePinnedHeader() {
    for (DiffMode mode : {DiffMode::Unified, DiffMode::Split}) {
        for (bool softWrap : {false, true}) {
            App* app = nullptr;
            Window* win = nullptr;
            DiffState* state = nullptr;
            OpenRevealBeforeFrame(&app, &win, &state, 300, mode, softWrap, 150,
                                  true);
            // This one gives the diff its width.
            TestDraw(win);
            AssertLineStaysClear(win, state);
            float gap = 0.f;
            utassert(DiffRowViewportPlace(state, 150, &gap, nullptr));
            utassert(state->pinnedBarHeight > 0.f);
            utassert(fabsf(gap - state->pinnedBarHeight) < 1.f);
            TestAppFree(app);
        }
    }
}

// The place of `line` after the frames a reveal needs, as a distance from
// the viewport top.
static float RevealPlace(int lines, DiffMode mode, bool softWrap, int line,
                         bool beforeFirstFrame) {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenRevealBeforeFrame(&app, &win, &state, lines, mode, softWrap, line,
                          beforeFirstFrame);
    for (int i = 0; i < 4; i++) TestDraw(win);
    auto position =
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, line);
    // The first of these pins the header, whose painted height the second
    // one uses.
    for (int i = 0; i < (beforeFirstFrame ? 0 : 2); i++) {
        state->ScrollToLine(position, nullptr);
        for (int f = 0; f < 4; f++) TestDraw(win);
    }
    float gap = 0.f;
    float bottom = 0.f;
    utassert(DiffRowViewportPlace(state, line, &gap, &bottom));
    utassert(bottom <= state->selectionViewport.h + 1.f);
    TestAppFree(app);
    return gap;
}

// diff/scroll_tests.rs
// a_line_revealed_before_the_first_frame_lands_where_a_later_reveal_puts_it.
static void ALineRevealedBeforeTheFirstFrameLandsWhereALaterRevealPutsIt() {
    const int cases[][2] = {{300, 1},   {300, 3}, {300, 296}, {300, 299},
                            {300, 300}, {3, 3},   {4, 4},     {8, 8}};
    for (const auto& item : cases) {
        int lines = item[0];
        int line = item[1];
        for (DiffMode mode : {DiffMode::Unified, DiffMode::Split}) {
            for (bool softWrap : {false, true}) {
                float opened = RevealPlace(lines, mode, softWrap, line, true);
                float later = RevealPlace(lines, mode, softWrap, line, false);
                utassert(fabsf(opened - later) < 1.f);
            }
        }
    }
}

// diff/scroll_tests.rs
// a_revealed_line_stays_clear_when_the_layout_changes_with_it.
static void ARevealedLineStaysClearWhenTheLayoutChangesWithIt() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    Entity<AnnotatedDiffHost> view;
    OpenAnnotatedDiff(&app, &win, &state, &view);
    auto position =
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 150);
    for (bool softWrap : {false, true}) {
        state->ScrollToLine(position, nullptr);
        view.Get(app)->softWrap = softWrap;
        AssertLineStaysClear(win, state);
    }
    TestAppFree(app);
}

// diff/scroll_tests.rs
// a_revealed_line_stays_clear_when_the_rows_change_with_it.
static void ARevealedLineStaysClearWhenTheRowsChangeWithIt() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    Entity<AnnotatedDiffHost> view;
    OpenAnnotatedDiff(&app, &win, &state, &view);
    auto position =
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 150);
    for (DiffMode mode : {DiffMode::Split, DiffMode::Unified}) {
        state->ScrollToLine(position, nullptr);
        state->SetMode(mode, nullptr);
        AssertLineStaysClear(win, state);
    }
    TestAppFree(app);
}

// diff/scroll_tests.rs a_scroll_right_after_revealing_a_line_goes_on_from_it.
static void AScrollRightAfterRevealingALineGoesOnFromIt() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    Entity<AnnotatedDiffHost> view;
    OpenAnnotatedDiff(&app, &win, &state, &view);
    auto position =
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 150);
    TestFocus(win, state->focus);
    // The first reveal pins a header, whose measured height the next ones use.
    state->ScrollToLine(position, nullptr);
    for (int i = 0; i < 3; i++) TestDraw(win);
    const char* keys[] = {"down", "up"};
    const float distances[] = {24.f, -24.f};
    for (int i = 0; i < 2; i++) {
        state->ScrollToLine(position, nullptr);
        for (int f = 0; f < 3; f++) TestDraw(win);
        float revealed = state->listScroll.offset;
        state->ScrollToLine(position, nullptr);
        TestSimulateKeystrokes(win, keys[i]);
        for (int f = 0; f < 3; f++) TestDraw(win);
        float moved = state->listScroll.offset - revealed;
        utassert(fabsf(moved - distances[i]) < 1.f);
    }
    TestAppFree(app);
}

// diff/scroll_tests.rs a_place_scrolled_to_after_a_line_is_exact.
static void APlaceScrolledToAfterALineIsExact() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    Entity<AnnotatedDiffHost> view;
    OpenAnnotatedDiff(&app, &win, &state, &view);
    state->ScrollToLine(
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 150),
        nullptr);
    state->ScrollToFile(StrL("long.txt"), nullptr);
    for (int i = 0; i < 3; i++) {
        TestDraw(win);
        utassert(TestNear(state->listScroll.offset, 0.f));
    }
    TestAppFree(app);
}

static const AccessibilityNode* DiffHeaderButton(Window* win, Str path,
                                                 bool expanded) {
    const TrArg name[] = {{"name", path}};
    Str label = TrFmtTemp(expanded ? "Diff.CollapseFile" : "Diff.ExpandFile",
                          name, dimofi(name));
    for (const AccessibilityNode& node : win->accessibility) {
        if (node.info.role == AccessibilityRole::Button &&
            node.info.hasExpanded && (bool)node.info.expanded == expanded &&
            StrEq(node.info.label, label)) {
            return &node;
        }
    }
    return nullptr;
}

// diff/scroll_tests.rs collapsing_the_scrolled_file_shows_its_header.
static void CollapsingTheScrolledFileShowsItsHeader() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state, false, true, true);
    Str first = StrL("long.txt");
    state->ScrollToLine(DiffLinePosition::New(first, DiffSide::Modified, 150),
                        nullptr);
    TestDraw(win);
    utassert(state->listScroll.offset > 0 && state->pinnedBarHeight > 0.f);
    const AccessibilityNode* pinned = DiffHeaderButton(win, first, true);
    utassert(pinned);
    if (pinned) {
        Point button = {pinned->bounds.CenterX(), pinned->bounds.CenterY()};
        float before = state->listScroll.offset;
        TestSimulateScrollWheel(win, button, {0, -40});
        TestDraw(win);
        utassert(state->listScroll.offset > before);
        TestSimulateScrollWheel(win, button, {-200, 0});
        TestDraw(win);
        utassert(state->horizontalScrollX > 0.f);
        pinned = DiffHeaderButton(win, first, true);
        utassert(pinned && TestNear(pinned->bounds.CenterX(), button.x));
        TestSimulateClick(win, button);
        TestDraw(win);
        utassert(state->IsFileCollapsed(first));
        utassertnear(state->listScroll.offset, state->headerRows[0] * 24.f);
        utassert(DiffHeaderButton(win, first, false));
    }
    TestAppFree(app);
}

static void TheNextFilePushesThePinnedHeaderOut() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state, false, true, true);
    Str first = StrL("long.txt");
    float nextTop = state->headerRows[1] * 24.f;
    state->listScroll.offset = nextTop - 48.f;
    TestDraw(win);
    const AccessibilityNode* button = DiffHeaderButton(win, first, true);
    utassert(button);
    if (button) {
        Bounds resting = button->bounds;
        state->listScroll.offset = nextTop - 20.f;
        TestDraw(win);
        button = DiffHeaderButton(win, first, true);
        utassert(button && button->bounds.y < resting.y);
    }
    state->listScroll.offset = nextTop;
    TestDraw(win);
    utassert(!DiffHeaderButton(win, first, true));
    utassert(DiffHeaderButton(win, StrL("second.txt"), true));
    TestAppFree(app);
}

// diff/scroll_tests.rs: switching at the top keeps the first header visible.
static void ModeSwitchAtTheTopKeepsTheFileHeaderInView() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state, true);
    utassert(state);
    if (state) {
        utassert(len(state->rows) > 0 && state->rows[0]
                                                 .kind == DiffRowKind::File);
        utassert(state->listScroll.offset == 0);
        Ctx cx = {app, win, win->frameArena, state->self.id};
        state->SetMode(DiffMode::Split, &cx);
        for (int i = 0; i < 3; i++) TestDraw(win);
        utassert(state->Mode() == DiffMode::Split);
        utassert(state->listScroll.offset == 0);
        utassert(len(state->headerRows) > 0 && state->headerRows[0] == 0);
    }
    TestAppFree(app);
}

// state.rs rebuild_at_anchor leaves the viewport alone while the top row
// stays the same, including a file header scrolled partway off. A mode
// switch that changes that row still restores the source line. The anchor
// and the selected range use source line numbers.
static void ModeSwitchPreservesTheSourceAnchorAndSelection() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state, false, false);
    Ctx cx{app, win, win->frameArena, state->self.id};
    state->listScroll.offset = 12.f;
    state->SetMode(DiffMode::Split, &cx);
    TestDraw(win);
    int top = state->ScrollItem();
    utassert(top == 0 && state->rows[top].kind == DiffRowKind::File);
    utassertnear(state->listScroll.offset, 12.f);

    Str path = StrL("long.txt");
    auto range = DiffLineRange::New(path, DiffSide::Modified, 43, 46);
    state->SetSelectedLines(true, range, &cx);
    state->ScrollToLine(DiffLinePosition::New(path, DiffSide::Modified, 45),
                        &cx);
    TestDraw(win);
    top = state->ScrollItem();
    state->SetMode(DiffMode::Unified, &cx);
    TestDraw(win);
    int unified = state->ScrollItem();
    utassert(unified > top && state->rows[unified].kind == DiffRowKind::Code &&
             state->rows[unified].modified == 44);
    utassertnear(state->listScroll.offset, unified * 24.f);
    utassert(state->HasSelectedLines() && state->SelectedLines().start == 43 &&
             state->SelectedLines().end == 46);
    TestAppFree(app);
}

// state.rs keyboard_select reveals a row without aligning it to the top.
static void ModeSwitchKeepsTheViewportAfterASelectionReveal() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state);
    Ctx cx{app, win, win->frameArena, state->self.id};
    state->SetMode(DiffMode::Split, &cx);
    TestDraw(win);
    TestFocus(win, state->focus);
    utassert(WindowDispatchAction(win, ActionOf(StrL("diff::ExtendDown"))));
    utassert(state->listScroll.pending &&
             state->listScroll.pendingStrategy == ScrollStrategy::Top);
    utassert(state->listScroll.pendingIx > 0);
    state->SetMode(DiffMode::Unified, &cx);
    TestDraw(win);
    utassertnear(state->listScroll.offset, 0.f);
    utassert(state->HasSelectedLines() && state->SelectedLines().start == 1 &&
             state->SelectedLines().end == 1);
    TestAppFree(app);
}

static const El* FindSplitCells(const El* el) {
    const El* first = el->first;
    const El* last = el->last;
    if (first && first != last && first->style.widthFrac > 0 &&
        last->style.widthFrac > 0) {
        return el;
    }
    for (const El* child = first; child; child = child->next) {
        if (const El* row = FindSplitCells(child)) {
            return row;
        }
    }
    return nullptr;
}

static void SplitRatioSizesTheRenderedColumns() {
    DiffFix fix;
    utassert(fix
                 .Load("--- a/split.txt\n+++ b/split.txt\n"
                       "@@ -1 +1 @@\n-old\n+new\n"));
    fix.state->SetMode(DiffMode::Split, &fix.cx);
    PaintCtx paint = {};
    paint.viewW = 400;
    paint.viewH = 200;
    auto check = [&](Diff* viewer, float expected) {
        El* root = viewer->IntoEl();
        LayoutEl(&paint, root, 0, 0, paint.viewW, paint.viewH, 14, Rgba{});
        const El* row = FindSplitCells(root);
        utassert(row);
        if (row) {
            utassertnear(row->first->w, 400 * expected);
            utassertnear(row->last->w, 400 * (1.f - expected));
        }
    };
    check(Diff::New(&fix.cx, fix.entity), 0.5f);
    const float ratios[] = {0.65f, -1.f, 2.f, NAN, HUGE_VALF};
    const float expected[] = {0.65f, 0.1f, 0.9f, 0.5f, 0.5f};
    for (int i = 0; i < (int)(sizeof(ratios) / sizeof(ratios[0])); i++) {
        check(Diff::New(&fix.cx, fix.entity)->SplitRatio(ratios[i]),
              expected[i]);
    }
}

struct HighlightCalls {
    int n = 0;
    char language[8][32];
    char text[8][160];
};

static void Remember(HighlightCalls* calls, Str language, Str text) {
    if (!calls || calls->n >= 8) return;
    int i = calls->n++;
    int n = len(language) < 31 ? len(language) : 31;
    if (language.s && n > 0) memcpy(calls->language[i], language.s, (size_t)n);
    calls->language[i][n] = 0;
    n = len(text) < 159 ? len(text) : 159;
    if (text.s && n > 0) memcpy(calls->text[i], text.s, (size_t)n);
    calls->text[i][n] = 0;
}

static bool HasBoth(const char* text) {
    return strstr(text, "open") && strstr(text, "close");
}

static void HighlightLet(void* data, Str language, Str text,
                         Vec<DiffSyntaxStyle>* out) {
    Remember((HighlightCalls*)data, language, text);
    int i = 0;
    while (i + 3 <= len(text)) {
        if (text.s[i] == 'l' && text.s[i + 1] == 'e' && text.s[i + 2] == 't') {
            DiffSyntaxStyle style;
            style.start = i;
            style.end = i + 3;
            style.weight = (uint16_t)FontWeight::Bold;
            VecAppend(*out, style);
            i += 3;
        } else {
            i++;
        }
    }
}

static void HighlightSplit(void*, Str, Str, Vec<DiffSyntaxStyle>* out) {
    int starts[] = {0, 5, 4};
    int ends[] = {3, 6, 6};
    for (int i = 0; i < 3; i++) {
        DiffSyntaxStyle style;
        style.start = starts[i];
        style.end = ends[i];
        style.weight = (uint16_t)FontWeight::Bold;
        VecAppend(*out, style);
    }
}

struct WordWeight {
    uint16_t weight = 0;
};

static void HighlightFirstWord(void* data, Str, Str text,
                               Vec<DiffSyntaxStyle>* out) {
    int end = len(text);
    for (int i = 0; i < len(text); i++) {
        if (text.s[i] == ' ') {
            end = i;
            break;
        }
    }
    DiffSyntaxStyle style;
    style.start = 0;
    style.end = end;
    style.weight = ((WordWeight*)data)->weight;
    VecAppend(*out, style);
}

// presentation.rs an_application_highlighter_styles_each_hunk_side_on_its_own
// and tests.rs
// setting_or_clearing_a_syntax_highlighter_prepares_the_files_again. The
// tree-sitter half of the second test is the scanner gap.
static void AnApplicationHighlighterStylesEachHunkSide() {
    const char* patch =
        "--- a/a.rs\n+++ b/a.rs\n@@ -1,2 +1,2 @@\n-let a = 1;\n+let a = "
        "2;\n /* open\n@@ -10,2 +10,2 @@\n close */\n-let old = 0;\n+let new "
        "= 0;\n";
    Vec<DiffFile*> files;
    utassert(Parse(patch, &files) && len(files) == 1);
    files[0]->WithLanguage(StrL("rust"));
    HighlightCalls calls;
    DiffFix fix;
    DiffFile* one[] = {files[0]};
    fix.state->SetFiles(one, 1, &fix.cx);
    files.len = 0;
    fix.state->WithSyntaxHighlighter(HighlightLet, &calls);
    fix.state->EnsurePresentation();
    utassert(calls.n == 4);
    for (int i = 0; i < calls.n; i++) {
        utassert(strcmp(calls.language[i], "rust") == 0);
        utassert(!HasBoth(calls.text[i]));
    }
    utassert(fix.state->SyntaxStyleCount(0, DiffSide::Modified, 0) == 1);
    DiffSyntaxStyle letStyle = fix.state
                                   ->SyntaxStyleAt(0, DiffSide::Modified, 0, 0);
    utassert(letStyle.start == 0 && letStyle.end == 3 &&
             letStyle.weight == (uint16_t)FontWeight::Bold);
    utassert(fix.state->SyntaxStyleCount(0, DiffSide::Original, 3) == 1);
    utassert(fix.state->SyntaxStyleCount(0, DiffSide::Modified, 1) == 0);

    calls.n = 0;
    fix.state->WithSyntaxMaxLineLength(5);
    fix.state->EnsurePresentation();
    utassert(fix.state->SyntaxStyleCount(0, DiffSide::Modified, 0) == 0);

    Vec<DiffFile*> accent;
    utassert(Parse("--- a/a.rs\n+++ b/a.rs\n@@ -1 +1 @@\n-let \xC3\xA9 = "
                   "1;\n+let \xC3\xA9 = 2;\n",
                   &accent) &&
             len(accent) == 1);
    accent[0]->WithLanguage(StrL("rust"));
    DiffFile* accented[] = {accent[0]};
    fix.state->SetFiles(accented, 1, &fix.cx);
    accent.len = 0;
    fix.state->WithSyntaxMaxLineLength(1000);
    fix.state->WithSyntaxHighlighter(HighlightSplit, nullptr);
    fix.state->EnsurePresentation();
    utassert(fix.state->SyntaxStyleCount(0, DiffSide::Modified, 0) == 2);
    DiffSyntaxStyle kept = fix.state
                               ->SyntaxStyleAt(0, DiffSide::Modified, 0, 0);
    DiffSyntaxStyle whole = fix.state
                                ->SyntaxStyleAt(0, DiffSide::Modified, 0, 1);
    utassert(kept.start == 0 && kept.end == 3);
    utassert(whole.start == 4 && whole.end == 6);

    WordWeight weight;
    weight.weight = (uint16_t)FontWeight::Bold;
    Vec<DiffFile*> again;
    utassert(Parse("--- a/a.rs\n+++ b/a.rs\n@@ -1 +1 @@\n-let a = 1;\n+let a "
                   "= 2;\n",
                   &again) &&
             len(again) == 1);
    again[0]->WithLanguage(StrL("rust"));
    DiffFile* doc[] = {again[0]};
    fix.state->SetFiles(doc, 1, &fix.cx);
    again.len = 0;
    fix.state->WithSyntaxHighlighter(HighlightFirstWord, &weight);
    fix.state->EnsurePresentation();
    utassert(fix.state->SyntaxStyleAt(0, DiffSide::Modified, 0, 0)
                 .weight == (uint16_t)FontWeight::Bold);
    weight.weight = (uint16_t)FontWeight::Light;
    fix.state->SetSyntaxHighlighter(HighlightFirstWord, &weight, &fix.cx);
    utassert(fix.state->SyntaxStyleAt(0, DiffSide::Modified, 0, 0)
                 .weight == (uint16_t)FontWeight::Light);
    fix.state->ClearSyntaxHighlighter(&fix.cx);
    utassert(fix.state->SyntaxStyleCount(0, DiffSide::Modified, 0) == 0);
}

static const DiffDecoration* At(const DiffDecoration* items, const char* path,
                                DiffSide side, int line) {
    return DiffDecorationAt(items, 3,
                            DiffLinePosition::New(Str(path), side, line));
}

// decoration_tests.rs: the last decoration covering a line is the one shown,
// and a cross-side range runs from its start onward and up to its end.
static void DecorationsCoverTheirRangeAndTheLastSuppliedWins() {
    Rgba red = Rgb(255, 0, 0);
    Rgba blue = Rgb(0, 0, 255);
    DiffDecoration items[3];
    items[0] = DiffDecoration::New(DiffLineRange::New(StrL("file.txt"),
                                                      DiffSide::Modified, 2, 4))
                   .WithBackground(red);
    items[1] = DiffDecoration::New(DiffLineRange::New(StrL("file.txt"),
                                                      DiffSide::Modified, 4, 4))
                   .WithBackground(blue);
    items[2] = DiffDecoration::New(
        DiffLineRange::New(StrL("cross.txt"), DiffSide::Original, 8, 3)
            .WithEndSide(DiffSide::Modified));
    utassert(At(items, "file.txt", DiffSide::Modified, 1) == nullptr);
    const DiffDecoration* line2 = At(items, "file.txt", DiffSide::Modified, 2);
    utassert(line2 && line2->Background() && RgbaEq(*line2->Background(), red));
    const DiffDecoration* line4 = At(items, "file.txt", DiffSide::Modified, 4);
    utassert(line4 && line4->Background() &&
             RgbaEq(*line4->Background(), blue));
    utassert(At(items, "file.txt", DiffSide::Modified, 5) == nullptr);
    utassert(At(items, "cross.txt", DiffSide::Original, 7) == nullptr);
    const DiffDecoration* crossOld =
        At(items, "cross.txt", DiffSide::Original, 9);
    utassert(crossOld && crossOld->Background() == nullptr);
    const DiffDecoration* crossNew =
        At(items, "cross.txt", DiffSide::Modified, 3);
    utassert(crossNew && crossNew->Background() == nullptr);
    utassert(At(items, "cross.txt", DiffSide::Modified, 4) == nullptr);
    utassert(At(items, "other.txt", DiffSide::Modified, 2) == nullptr);
}

struct DiffHighlightView {
    Entity<DiffState> state;
    DiffSpanHighlight spans[4];
    bool wrap = false;
    bool syntax = false;

    static El* Render(DiffHighlightView* self, Ctx* cx) {
        return Diff::New(cx, self->state)
            ->SyntaxHighlight(self->syntax)
            ->SoftWrap(self->wrap)
            ->SpanHighlights(self->spans, 4)
            ->IntoEl();
    }
};

static El* FindDiffCodeRun(El* root, Str text) {
    if (StrEq(root->text, text)) return root;
    for (El* child = root->first; child; child = child->next) {
        if (El* match = FindDiffCodeRun(child, text)) return match;
    }
    return nullptr;
}

struct DiffWorkerHighlightProbe {
    Mutex lock;
    int calls = 0;
    int disposed = 0;
    bool onMainThread = false;
    bool correctLanguage = true;
};

struct DiffWorkerHighlightData {
    DiffWorkerHighlightProbe* probe;
    FontWeight weight;
};

static void HighlightOwnedWord(void* data, Str language, Str text,
                               Vec<DiffSyntaxStyle>* out) {
    auto* payload = static_cast<DiffWorkerHighlightData*>(data);
    auto& probe = *payload->probe;
    probe.lock.Lock();
    probe.calls++;
    probe.onMainThread |= ExecOnMainThread();
    probe.correctLanguage &= StrEq(language, "app-language");
    probe.lock.Unlock();
    if (len(text) < 3) return;
    DiffSyntaxStyle style;
    style.end = 3;
    style.weight = (uint16_t)payload->weight;
    VecAppend(*out, style);
}

static void DisposeOwnedDiffHighlighter(void* data) {
    auto* payload = static_cast<DiffWorkerHighlightData*>(data);
    auto& probe = *payload->probe;
    probe.lock.Lock();
    probe.disposed++;
    probe.lock.Unlock();
    delete payload;
}

// Rust retains its Send + Sync callback through presentation replacement.
static void OwnedDiffHighlighterPreparesOnTheExecutorAndDisposesOnce() {
    DiffWorkerHighlightProbe first;
    DiffWorkerHighlightProbe second;
    App* app = TestAppNew();
    Init(app);
    auto view = EntityNew<DiffHighlightView>(app);
    auto* self = view.Get(app);
    self->syntax = true;
    self->state = EntityNew<DiffState>(app);
    auto* state = self->state.Get(app);
    state->Bind(app, self->state);
    state->WithInlineUnit(false, DiffInlineUnit::Word);
    state->WithBackgroundSyntaxHighlighter(
        &HighlightOwnedWord,
        new DiffWorkerHighlightData{&first, FontWeight::Bold},
        &DisposeOwnedDiffHighlighter);
    Vec<DiffFile*> files;
    utassert(
        Parse("--- a/custom.txt\n+++ b/custom.txt\n@@ -1 +1 @@\n"
              "-key old\n+key new\n",
              &files));
    files[0]->WithLanguage(StrL("app-language"));
    state->SetFiles(files.els, len(files), nullptr);
    Window* win = TestWindowOpen(app, view, 400, 320);
    utassert(state->presentationJob && !len(state->syntaxSpans));

    Ctx cx{app, win, win->frameArena, self->state.id};
    state->SetBackgroundSyntaxHighlighter(
        &HighlightOwnedWord,
        new DiffWorkerHighlightData{&second, FontWeight::Light},
        &DisposeOwnedDiffHighlighter, &cx);
    TestRunUntilParked(app);
    utassert(first.disposed == 1);
    utassert(second.calls == 2 && second.correctLanguage);
    utassert(second.onMainThread == !ExecHasThreads());
    utassert(second.disposed == 0);
    utassert(state->SyntaxStyleCount(0, DiffSide::Modified, 0) == 1);
    utassert(state->SyntaxStyleAt(0, DiffSide::Modified, 0, 0)
                 .weight == (uint16_t)FontWeight::Light);
    state->SetSyntaxMaxLineLength(0, &cx);
    TestRunUntilParked(app);
    utassert(second.calls == 4 && !len(state->syntaxSpans));
    TestAppFree(app);
    utassert(second.disposed == 1);
}

// presentation.rs syntax_spans scans each hunk side independently.
static void BuiltInDiffSyntaxLandsFromTheExecutorAndResetsAtHunks() {
    App* app = TestAppNew();
    Init(app);
    auto view = EntityNew<DiffHighlightView>(app);
    auto* self = view.Get(app);
    self->syntax = true;
    self->state = EntityNew<DiffState>(app);
    auto* state = self->state.Get(app);
    state->Bind(app, self->state);
    state->WithInlineUnit(false, DiffInlineUnit::Word);
    Vec<DiffFile*> files;
    utassert(
        Parse("--- a/code.rs\n+++ b/code.rs\n@@ -1,2 +1,2 @@\n"
              " /* opening\n \tlet inside\n@@ -10,2 +10,2 @@\n"
              " close */\n-\tfn before<T>() {}\n+\tfn after<T>() {}\n",
              &files));
    state->SetFiles(files.els, len(files), nullptr);
    Window* win = TestWindowOpen(app, view, 400, 320);
    utassert(state->presentationJob && !len(state->syntaxSpans));
    TestRunUntilParked(app);
    utassert(!state->presentationJob);
    const DiffSide sides[] = {DiffSide::Original, DiffSide::Modified};
    for (DiffSide side : sides) {
        bool comment = false;
        bool commentAfterGap = false;
        bool keyword = false;
        bool function = false;
        for (const auto& span : state->syntaxSpans) {
            if (span.side != (uint8_t)side) continue;
            if (span.line == 1 && span.token == SyntaxTok::Comment) {
                comment = span.start == 0 && span.end == 14;
            }
            if (span.line == 2 && span.token == SyntaxTok::Comment) {
                commentAfterGap = true;
            }
            if (span.line == 3 && span.token == SyntaxTok::Keyword) {
                keyword = span.start == 4 && span.end == 6;
            }
            if (span.line == 3 && span.token == SyntaxTok::Function) {
                function = span.start == 7 &&
                           span.end == (side == DiffSide::Original ? 13 : 12);
            }
        }
        utassert(comment && !commentAfterGap && keyword && function);
    }
    El* root = EntityRender(app, win, win->frameArena, view.id);
    LayoutEl(&win->paint, root, 0, 0, 400, 320, 14, {});
    utassert(FindDiffCodeRun(root, StrL("fn")));

    state->SetSyntaxMaxLineLength(5, nullptr);
    TestDraw(win);
    TestRunUntilParked(app);
    utassert(!len(state->syntaxSpans));
    TestAppFree(app);
}

// state.rs ensure_presentation drops a preparation from a replaced patch.
static void InlinePresentationLandsProgressivelyAndDropsReplacedPatches() {
    App* app = TestAppNew();
    Init(app);
    auto view = EntityNew<DiffHighlightView>(app);
    auto* self = view.Get(app);
    self->state = EntityNew<DiffState>(app);
    auto* state = self->state.Get(app);
    state->Bind(app, self->state);
    Vec<DiffFile*> files;
    utassert(
        Parse("--- a/old.txt\n+++ b/old.txt\n@@ -1 +1 @@\n"
              "-word old\n+word new\n",
              &files));
    state->SetFiles(files.els, len(files), nullptr);
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    utassert(win && state->presentationJob &&
             state->presentationPreparedFiles == 0);
    utassert(state->FileAt(0)->InlineCount(DiffSide::Modified, 0) == 0);

    VecClear(files);
    utassert(
        Parse("diff --git a/one.txt b/one.txt\n"
              "--- a/one.txt\n+++ b/one.txt\n@@ -1 +1 @@\n"
              "-word first\n+word second\n"
              "diff --git a/two.txt b/two.txt\n"
              "--- a/two.txt\n+++ b/two.txt\n@@ -1 +1 @@\n"
              "-another bad\n+another good\n",
              &files));
    state->SetFiles(files.els, len(files), nullptr);
    TestDraw(win);
    utassert(state->presentationJob && state->presentationPreparedFiles == 0);
    TestRunUntilParked(app);
    utassert(!state->presentationJob && state->presentationPreparedFiles == 2);
    for (int file = 0; file < 2; file++) {
        const auto* source = state->FileAt(file);
        int count = 0;
        const auto* runs = source->InlineAt(DiffSide::Modified, 0, &count);
        int expected = file == 0 ? 5 : 8;
        utassert(runs && count == 1 && runs[0].start == expected);
    }
    TestAppFree(app);
}

// diff/mod.rs line_highlights layers explicit spans over the inline changes.
static void InlineChangesPaintBothSidesAndRespectExplicitSpanPriority() {
    App* app = TestAppNew();
    Init(app);
    auto view = EntityNew<DiffHighlightView>(app);
    auto* self = view.Get(app);
    self->state = EntityNew<DiffState>(app);
    auto* state = self->state.Get(app);
    state->Bind(app, self->state);
    Vec<DiffFile*> files;
    utassert(
        Parse("--- a/hi.txt\n+++ b/hi.txt\n@@ -1 +1 @@\n"
              "-\tlet total = price;\n+\tlet total = cost;\n",
              &files));
    state->SetFiles(files.els, len(files), nullptr);
    state->EnsurePresentation();

    auto modified =
        DiffLinePosition::New(StrL("hi.txt"), DiffSide::Modified, 1);
    Rgba explicitColor = Rgb(0, 0, 255);
    self->spans[0] = DiffSpanHighlight::New(modified, {14, 16})
                         .WithBackground(explicitColor);
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    const Theme& theme = ActiveTheme(app);
    for (int pass = 0; pass < 2; pass++) {
        self->wrap = pass != 0;
        El* root = EntityRender(app, win, win->frameArena, view.id);
        LayoutEl(&win->paint, root, 0, 0, 400, 200, 14, Rgba{});
        const El* oldRun =
            FindDiffCodeRun(root, StrL("    let total = price;"));
        const El* newRun = FindDiffCodeRun(root, StrL("    let total = cost;"));
        utassert(oldRun && oldRun->nWashes == 1);
        utassert(newRun && newRun->nWashes == 3);
        if (oldRun && oldRun->nWashes == 1) {
            const TextSpan& wash = oldRun->washes[0];
            utassert(wash.lo == 16 && wash.hi == 21);
            utassert(RgbaEq(wash.bg, RgbaOpacity(theme.danger, 0.3f)));
        }
        if (newRun && newRun->nWashes == 3) {
            const TextSpan* wash = newRun->washes;
            utassert(wash[0].lo == 16 && wash[0].hi == 17);
            utassert(wash[1].lo == 17 && wash[1].hi == 19);
            utassert(wash[2].lo == 19 && wash[2].hi == 20);
            utassert(RgbaEq(wash[0].bg, RgbaOpacity(theme.success, 0.3f)));
            utassert(RgbaEq(wash[1].bg, explicitColor));
        }
    }
    TestAppFree(app);
}

// decoration_tests.rs span_highlights_group_by_line_in_supplied_order.
static void SpanHighlightsKeepLineAndOrderThroughTabExpansion() {
    App* app = TestAppNew();
    Init(app);
    auto view = EntityNew<DiffHighlightView>(app);
    auto* self = view.Get(app);
    self->state = EntityNew<DiffState>(app);
    auto* state = self->state.Get(app);
    state->Bind(app, self->state);
    state->WithMode(DiffMode::Unified);
    Vec<DiffFile*> files;
    DiffParseError error;
    Str original = StrL(
        "\t\xc3\xa9"
        "abc");
    utassert(DiffFile::Parse(fmt("--- a/hi.txt\n+++ b/hi.txt\n"
                                 "@@ -1 +1 @@\n-%s\n+other\n",
                                 original),
                             &files, &error));
    state->SetFiles(files.els, len(files), nullptr);
    VecReset(files);

    Rgba red = Rgb(255, 0, 0);
    Rgba blue = Rgb(0, 0, 255);
    auto originalLine =
        DiffLinePosition::New(StrL("hi.txt"), DiffSide::Original, 1);
    auto modifiedLine =
        DiffLinePosition::New(StrL("hi.txt"), DiffSide::Modified, 1);
    self->spans[0] = DiffSpanHighlight::New(originalLine, {0, 3})
                         .WithBackground(red)
                         .WithForeground(blue);
    self->spans[1] = DiffSpanHighlight::New(modifiedLine, {1, 3});
    self->spans[2] = DiffSpanHighlight::New(originalLine, {1, 4});
    self->spans[3] = DiffSpanHighlight::New(originalLine, {100, 200});
    Window* win = TestWindowOpen(app, view, 400, 200, 1);
    El* root = EntityRender(app, win, win->frameArena, view.id);
    LayoutEl(&win->paint, root, 0, 0, 400, 200, 14, Rgba{});
    El* oldRun = FindDiffCodeRun(root, StrL("    \xc3\xa9"
                                            "abc"));
    El* newRun = FindDiffCodeRun(root, StrL("other"));
    utassert(oldRun && oldRun->nWashes == 2 && oldRun->nSpans == 1);
    if (oldRun && oldRun->nWashes == 2 && oldRun->nSpans == 1) {
        utassert(oldRun->washes[0].lo == 0 && oldRun->washes[0].hi == 4);
        utassert(RgbaEq(oldRun->washes[0].bg, red));
        utassert(oldRun->washes[1].lo == 4 && oldRun->washes[1].hi == 7);
        utassert(RgbaEq(oldRun->washes[1].bg,
                        RgbaOpacity(ActiveTheme(app).warning, 0.5f)));
        utassert(oldRun->spans[0].lo == 0 && oldRun->spans[0].hi == 6);
        utassert(RgbaEq(oldRun->spans[0].color, blue));
    }
    utassert(newRun && newRun->nWashes == 1 && newRun->nSpans == 0);
    if (newRun && newRun->nWashes == 1)
        utassert(newRun->washes[0].lo == 1 && newRun->washes[0].hi == 3);
    TestAppFree(app);
}

struct MarkerHost {
    Entity<DiffState> state;
    bool loaded = false;
    DiffDecoration decoration = {};
    DiffGutterMarker markers[2] = {};
    bool sawSecond = false;
    bool placed = false;
    float x = 0;
    float y = 0;
    int clicks = 0;
    DiffLinePosition shown = {};
    DiffLinePosition clicked = {};

    static void Remember(PaintCtx*, El* e, void* user) {
        MarkerHost* self = (MarkerHost*)user;
        if (!e || e->w <= 0 || e->h <= 0) return;
        self->x = e->x + e->w * 0.5f;
        self->y = e->y + e->h * 0.5f;
        self->placed = true;
    }
    static void OnClick(MarkerHost* self, Ctx* cx, const ClickEvent*) {
        self->clicks++;
        self->clicked = self->shown;
        Notify(cx);
    }
    static El* RenderMarker(Ctx* cx, const DiffGutterMarker* marker,
                            void* user) {
        MarkerHost* self = (MarkerHost*)user;
        if (StrEq(marker->Id(), StrL("second"))) {
            self->sawSecond = true;
            return Div(cx->a);
        }
        self->shown = marker->Position();
        El* el = Div(cx->a)
                     ->Id(StrL("marker-first"))
                     ->W(12)
                     ->H(12)
                     ->OnClick(Listen(cx, &MarkerHost::OnClick));
        el->prePaint = &MarkerHost::Remember;
        el->customUser = self;
        return el;
    }
    static El* Render(MarkerHost* self, Ctx* cx) {
        if (!self->loaded) {
            self->state = EntityNew<DiffState>(cx->app);
            DiffState* st = self->state.Get(cx);
            st->Bind(cx->app, self->state);
            const char* patch =
                "--- a/file.txt\n"
                "+++ b/file.txt\n"
                "@@ -1,3 +1,3 @@\n"
                " one\n"
                "-two\n"
                "+TWO\n"
                " three\n";
            Vec<DiffFile*> files;
            DiffParseError error = {};
            if (DiffFile::Parse(Str(patch), &files, &error)) {
                st->SetFiles(files.els, len(files), cx);
            }
            DiffLinePosition line =
                DiffLinePosition::New(StrL("file.txt"), DiffSide::Modified, 2);
            self->decoration = DiffDecoration::New(
                DiffLineRange::New(StrL("file.txt"), DiffSide::Modified, 1, 3));
            self->markers[0] = DiffGutterMarker::New(StrL("first"), line)
                                   .WithLabel(StrL("Open comment"));
            self->markers[1] = DiffGutterMarker::New(StrL("second"), line);
            self->loaded = true;
        }
        return Diff::New(cx, self->state)
            ->Decorations(&self->decoration, 1)
            ->GutterMarkers(self->markers, 2)
            ->RenderGutterMarker(&MarkerHost::RenderMarker, self)
            ->IntoEl();
    }
};

// decoration_tests.rs gutter_markers_activate_without_selecting_lines.
static void GutterMarkersActivateWithoutSelectingLines() {
    App* app = TestAppNew();
    Init(app);
    Entity<MarkerHost> view = EntityNew<MarkerHost>(app);
    Window* win = TestWindowOpen(app, view, 600, 400);
    for (int i = 0; i < 3; i++) TestDraw(win);
    MarkerHost* self = view.Get(app);
    utassert(self && !self->sawSecond && self->placed);
    if (self && self->placed) {
        TestSimulateClick(win, Point{self->x, self->y});
    }
    utassert(self && self->clicks == 1);
    utassert(self && self->clicked.side == DiffSide::Modified &&
             self->clicked.line == 2);
    DiffState* st = self ? self->state.Get(app) : nullptr;
    utassert(st && !st->HasSelectedLines());
    TestAppFree(app);
}

// diff/review_tests.rs: all_files_collapse_and_expand_together.
static void AllFilesCollapseAndExpandTogether() {
    DiffFix fix;
    const char* patch =
        "diff --git a/first.txt b/first.txt\n--- a/first.txt\n+++ b/first.txt\n"
        "@@ -1 +1 @@\n-one\n+ONE\n"
        "diff --git a/second.txt b/second.txt\n--- a/second.txt\n+++ "
        "b/second.txt\n"
        "@@ -1 +1 @@\n-two\n+TWO\n";
    utassert(fix.Load(patch));
    DiffState* state = fix.state;
    Str first = StrL("first.txt"), second = StrL("second.txt");
    state->SetAllFilesCollapsed(true, &fix.cx);
    utassert(state->IsFileCollapsed(first));
    utassert(state->IsFileCollapsed(second));
    utassert(state->RowCount() == 2);
    if (state->RowCount() == 2) {
        utassert(state->Rows()[0].kind == DiffRowKind::File);
        utassert(state->Rows()[1].kind == DiffRowKind::File);
    }
    state->SetAllFilesCollapsed(false, &fix.cx);
    utassert(!state->IsFileCollapsed(first));
    utassert(!state->IsFileCollapsed(second));
    utassert(CodeRows(state, 0) > 0 && CodeRows(state, 1) > 0);

    state->SetFileCollapsed(first, true, &fix.cx);
    state->SetAllFilesCollapsed(true, &fix.cx);
    utassert(state->IsFileCollapsed(second));
    state->SetAllFilesCollapsed(false, &fix.cx);
    Str subset[] = {second, StrL("missing.txt"), second};
    state->SetFilesCollapsed(subset, dimof(subset), true, &fix.cx);
    utassert(!state->IsFileCollapsed(first));
    utassert(state->IsFileCollapsed(second));
    utassert(len(state->emitted) == 0);
}

// diff/conflict.rs excerpts_keep_each_parts_line_numbers.
static void ExcerptsKeepEachPartsLineNumbers() {
    DiffExcerpt parts[3];
    parts[0].first = 40;
    parts[0].text = StrL("fn a() {\n}\n");
    parts[1].first = 90;
    parts[1].text = StrL("fn b() {}");
    parts[2].first = 120;
    parts[2].text = StrL("fn c() {}\n");
    DiffFile* file = DiffFile::Excerpts(StrL("src/lib.rs"), parts, 3);
    utassert(file->Status() == DiffFileStatus::Unchanged);
    int count = file->LinesCount(DiffSide::Modified);
    utassert(count == 4);
    const size_t want[] = {40, 41, 90, 120};
    for (int ix = 0; ix < count && ix < 4; ix++)
        utassert(file->LineNumber(DiffSide::Modified, ix) == want[ix]);
    utassert(file->LineIndex(DiffSide::Modified, 90) == 2);
    utassert(file->LineIndex(DiffSide::Modified, 60) < 0);
    // A part without a final newline does not swallow the next one.
    Arena* a = ArenaNew();
    utassert(StrEq(file->TextForLines(a, DiffSide::Modified, 90, 120),
                   "fn b() {}\nfn c() {}\n"));
    ArenaDelete(a);
    delete file;
}

// diff/pointer_tests.rs Host: a diff with an underlined, transparent span
// highlight and every pointer handler, recording what each heard.
struct PointerHost {
    struct Heard {
        bool has = false;
        size_t line = 0;
        int offset = 0;
        Str text = {};
        bool platform = false;
    };
    Entity<DiffState> state;
    DiffSpanHighlight span = {};
    // Whether the text handler claims the clicks it hears.
    bool claim = true;
    Heard hovered[8] = {};
    int hoveredCount = 0;
    Heard textClicks[8] = {};
    int textClickCount = 0;
    size_t lineClicks[8] = {};
    int lineClickCount = 0;
    bool softWrap = false;
    DiffAnnotation annotation = {};
    float annotationHeight = 0;
    bool enableAddAnnotation = false;
    bool showTouchMenu = false;
    int annotationPresses = 0;
    DiffLineRange annotationRange = {};

    static El* RenderAnnotation(Ctx* cx, const DiffAnnotation*, void* user) {
        return Div(cx->a)->H(static_cast<PointerHost*>(user)->annotationHeight);
    }

    static void AddAnnotation(Ctx*, const DiffLineRange* range, void* user) {
        auto* self = static_cast<PointerHost*>(user);
        self->annotationPresses++;
        self->annotationRange = *range;
    }

    static void OnTextHover(Ctx*, const DiffTextPosition* hit,
                            Modifiers modifiers, void* user) {
        auto* self = (PointerHost*)user;
        if (self->hoveredCount >= 8) return;
        Heard& heard = self->hovered[self->hoveredCount++];
        heard.has = hit != nullptr;
        if (hit) {
            heard.line = hit->Position().Line();
            heard.offset = hit->Offset();
            heard.text = hit->Text();
        }
        heard.platform = modifiers.platform;
    }
    static bool OnTextClick(Ctx*, const DiffTextPosition* hit,
                            const ClickEvent*, void* user) {
        auto* self = (PointerHost*)user;
        if (self->textClickCount < 8) {
            self->textClicks[self->textClickCount].line = hit->Position()
                                                              .Line();
            self->textClicks[self->textClickCount].offset = hit->Offset();
            self->textClickCount++;
        }
        return self->claim;
    }
    static void OnLineClick(Ctx*, const DiffLinePosition* position,
                            const ClickEvent*, void* user) {
        auto* self = (PointerHost*)user;
        if (self->lineClickCount < 8)
            self->lineClicks[self->lineClickCount++] = position->Line();
    }
    static El* Render(PointerHost* self, Ctx* cx) {
        El* root = Div(cx->a)->W(600)->H(400)->Child(
            Diff::New(cx, self->state)
                ->SoftWrap(self->softWrap)
                ->Annotations(&self->annotation, self->annotation.hasPosition)
                ->RenderAnnotation(&PointerHost::RenderAnnotation, self)
                ->OnAddAnnotation(self->enableAddAnnotation
                                      ? &PointerHost::AddAnnotation
                                      : nullptr,
                                  self)
                ->SpanHighlights(&self->span, 1)
                ->OnTextHover(&PointerHost::OnTextHover, self)
                ->OnTextClick(&PointerHost::OnTextClick, self)
                ->OnLineClick(&PointerHost::OnLineClick, self)
                ->IntoEl());
        if (self->showTouchMenu) {
            if (El* menu = WindowTouchSelectionOverlay(cx)) root->Child(menu);
        }
        return root;
    }
};

struct PointerStage {
    App* app = nullptr;
    Window* win = nullptr;
    PointerHost* host = nullptr;
};

static PointerStage StagePointer(bool claim, Str patch = {},
                                 DiffMode mode = DiffMode::Unified) {
    PointerStage stage;
    stage.app = TestAppNew();
    Init(stage.app);
    auto view = EntityNew<PointerHost>(stage.app);
    PointerHost* host = view.Get(stage.app);
    host->claim = claim;
    host->state = EntityNew<DiffState>(stage.app);
    DiffState* state = host->state.Get(stage.app);
    state->Bind(stage.app, host->state);
    Vec<DiffFile*> files;
    DiffParseError error;
    if (!patch.s) {
        patch = StrL(
            "--- a/file.rs\n+++ b/file.rs\n"
            "@@ -1 +1,2 @@\n"
            " fn place() {}\n"
            "+fn other() {}\n");
    }
    utassert(DiffFile::Parse(patch, &files, &error));
    state->WithMode(mode);
    state->SetFiles(files.els, len(files), nullptr);
    host->span =
        DiffSpanHighlight::New(
            DiffLinePosition::New(StrL("file.rs"), DiffSide::Modified, 1),
            {3, 8})
            .WithBackground(Rgba{0, 0, 0, 0})
            .WithUnderline();
    stage.win = TestWindowOpen(stage.app, view, 600, 400);
    for (int i = 0; i < 3; i++) TestDraw(stage.win);
    stage.host = host;
    return stage;
}

static void DiffViewportHasALocalizedDocumentName() {
    PointerStage stage = StagePointer(false);
    Str priorLocale = LocaleNow();
    auto hasDocumentName = [&](Str name) {
        for (const auto& node : stage.win->accessibility) {
            if (node.info.role == AccessibilityRole::Document &&
                StrEq(node.info.PlatformName(), name))
                return true;
        }
        return false;
    };
    LocaleSet(StrL("pt-BR"));
    TestDraw(stage.win);
    utassert(hasDocumentName(StrL("Diff de file.rs")));

    LocaleSet(StrL("en"));
    auto* state = stage.host->state.Get(stage.app);
    Vec<DiffFile*> files;
    if (Parse("--- a/file.rs\n+++ b/file.rs\n@@ -1 +1 @@\n-a\n+b\n"
              "--- a/other.rs\n+++ b/other.rs\n@@ -1 +1 @@\n-c\n+d\n",
              &files)) {
        state->SetFiles(files.els, len(files), nullptr);
        TestDraw(stage.win);
        utassert(hasDocumentName(StrL("Diff for 2 files")));
    } else {
        utassert(false);
    }
    state->SetFiles(nullptr, 0, nullptr);
    TestDraw(stage.win);
    utassert(hasDocumentName(StrL("Diff for 0 files")));
    LocaleSet(priorLocale);
    TestAppFree(stage.app);
}

static void DiffLineNumberButtonsNameTheirSideAndLine() {
    PointerStage stage = StagePointer(false, {}, DiffMode::Split);
    Str priorLocale = LocaleNow();
    LocaleSet(StrL("en"));
    TestDraw(stage.win);
    bool original = false;
    bool modified = false;
    for (const auto& node : stage.win->accessibility) {
        if (node.info.role != AccessibilityRole::Button) continue;
        original |=
            StrEq(node.info.PlatformName(), StrL("Select Original line 1"));
        modified |=
            StrEq(node.info.PlatformName(), StrL("Select Modified line 2"));
    }
    utassert(original && modified);
    LocaleSet(priorLocale);
    TestAppFree(stage.app);
}

// A point inside the painted run of the modified side's `lineIx`, `inset`
// from its left edge, and one past the run's right edge.
static bool PointerPoints(Window* win, int lineIx, float inset, Point* onText,
                          Point* pastEnd) {
    Bounds bounds;
    if (!DiffRunBounds(win, DiffSide::Modified, lineIx, &bounds)) return false;
    float y = bounds.CenterY();
    *onText = Point{bounds.x + inset, y};
    *pastEnd = Point{bounds.Right() + 40, y};
    return true;
}

static void TouchHandlesExtendAndCopyTheDiffSourceRange() {
    PointerStage stage = StagePointer(false);
    Bounds row;
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 1, &row));
    float cell = MeasureText(&stage.win->paint, StrL("f"),
                             ThemeFontSize(stage.app), 0, false, kFontMono)
                     .w;
    Point word = {row.x + 4.5f * cell, row.CenterY()};
    auto gesture = [&](PlatformInput input) {
        WindowDispatchInput(stage.win, &input);
        TestDraw(stage.win);
    };
    gesture(InputLongPress(TouchPhase::Started, word, word));
    gesture(InputLongPress(TouchPhase::Ended, word, word));
    TouchSelectionSnapshot snapshot;
    bool selected = WindowSelectionTouchSnapshot(stage.win, &snapshot);
    utassert(selected && snapshot.startVisible && snapshot.endVisible &&
             snapshot.menuOpen);
    if (selected) {
        auto primitives = [&]() {
            Bounds damage;
            scene::FrameBegin(&stage.win->paint);
            TestDraw(stage.win);
            scene::FrameEnd(&stage.win->paint, &damage);
            return scene::Stats(&stage.win->paint).prims;
        };
        int withHandles = primitives();
        TouchSelectionSource source = stage.win->sel->touchSource;
        stage.win->sel->touchSource = {};
        int withoutHandles = primitives();
        stage.win->sel->touchSource = source;
        utassert(withHandles == withoutHandles + 4);

        char buf[64];
        int copied = TextSelection::SelectedText(stage.win, stage.app, buf,
                                                 (int)sizeof(buf));
        utassert(StrEq(Str(buf, copied), "other"));
        Bounds knob = TouchHandle::KnobBounds(SelectionEdge::End, snapshot.end);
        Point start = {knob.CenterX(), knob.CenterY()};
        Point moved = {start.x + cell * 2, start.y};
        gesture(InputTouchDrag(TouchPhase::Started, start, start));
        gesture(InputTouchDrag(TouchPhase::Moved, start, moved));
        gesture(InputTouchDrag(TouchPhase::Ended, start, moved));
        copied = TextSelection::SelectedText(stage.win, stage.app, buf,
                                             (int)sizeof(buf));
        utassert(StrEq(Str(buf, copied), "other()"));

        utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot));
        knob = TouchHandle::KnobBounds(SelectionEdge::End, snapshot.end);
        Point drag = {knob.CenterX(), knob.CenterY()};
        gesture(InputTouchDrag(TouchPhase::Started, drag, drag));
        utassert(stage.win->sel->hasTouchEdgeDrag);

        DiffState* state = stage.host->state.Get(stage.app);
        DiffFile* replacement =
            DiffFile::Unchanged(StrL("file.rs"), StrL("fn replacement() {}"));
        state->SetFiles(&replacement, 1, nullptr);
        utassert(!stage.win->sel->hasTouchEdgeDrag);
        utassert(!stage.win->sel->touchSource.entity.IsValid());
        utassert(!TextSelection::HasSelection(stage.win, stage.app));
        TestDraw(stage.win);
    }
    utassert(!WindowSelectionTouchSnapshot(stage.win, &snapshot));
    TestAppFree(stage.app);
}

static void DiffTouchHandlesFollowRightToLeftCarets() {
    PointerStage stage = StagePointer(false, StrL("--- /dev/null\n"
                                                  "+++ b/file.txt\n"
                                                  "@@ -0,0 +1 @@\n"
                                                  "+alpha \xd7\x90\n"));
    Bounds row;
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 0, &row));
    float cell = MeasureText(&stage.win->paint, StrL("a"),
                             ThemeFontSize(stage.app), 0, false, kFontMono)
                     .w;
    Point at = {row.x + cell * 2.1f, row.CenterY()};
    PlatformInput start = InputLongPress(TouchPhase::Started, at, at);
    PlatformInput end = InputLongPress(TouchPhase::Ended, at, at);
    WindowDispatchInput(stage.win, &start);
    WindowDispatchInput(stage.win, &end);
    auto* state = stage.host->state.Get(stage.app);
    state->textSelection.anchor = len(StrL("alpha "));
    state->textSelection.cursor = len(StrL("alpha \xd7\x90"));
    TestDraw(stage.win);

    TouchSelectionSnapshot snapshot;
    utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot) &&
             snapshot.startVisible && snapshot.endVisible);
    // The Node test host has no native bidi caret geometry.
    for (const DiffCodeRunGeometry& run : state->codeRuns) {
        float x = 0, y = 0, height = 0;
        if (run.side == DiffSide::Modified &&
            TextLayoutCaretPoint(run.layout, run.text,
                                 state->textSelection.anchor, false, &x, &y,
                                 &height)) {
            utassert(snapshot.start.x > snapshot.end.x);
            utassertnear(snapshot.start.x, run.bounds.x + x);
            break;
        }
    }
    char copy[16];
    int count =
        TextSelection::SelectedText(stage.win, stage.app, copy, sizeof(copy));
    utassert(StrEq(Str(copy, count), "\xd7\x90"));
    TestAppFree(stage.app);
}

static void TouchCopyMenuKeepsLargeDiffSource() {
    constexpr int lineCount = 720;
    StrBuilder patch;
    patch.Append(StrL("--- a/file.rs\n+++ b/file.rs\n"));
    patch.Append(fmt("@@ -1,%d +1,%d @@\n", lineCount, lineCount));
    patch.Append(StrL("-  fn old() {}\r\n+  fn first() {}\r\n"));
    for (int i = 1; i < lineCount; i++) {
        patch
            .Append(StrL("     0123456789012345678901234567890123456789"
                         "0123456789012345678901234567890123456789"
                         "01234567890123456789 \u03b2\r\n"));
    }
    PointerStage stage = StagePointer(false, Str(patch.els, len(patch)));
    stage.host->showTouchMenu = true;
    Bounds row;
    bool found = DiffRunBounds(stage.win, DiffSide::Modified, 0, &row);
    utassert(found);
    if (found) {
        float cell = MeasureText(&stage.win->paint, StrL("f"),
                                 ThemeFontSize(stage.app), 0, false, kFontMono)
                         .w;
        Point word = {row.x + 3.f * cell, row.CenterY()};
        PlatformInput press = InputLongPress(TouchPhase::Started, word, word);
        WindowDispatchInput(stage.win, &press);
        TestDraw(stage.win);
        PlatformInput release = InputLongPress(TouchPhase::Ended, word, word);
        WindowDispatchInput(stage.win, &release);
        DiffState* state = stage.host->state.Get(stage.app);
        Str source = state->files[0]->Source(DiffSide::Modified);
        utassert(len(source) > 64 * 1024);
        // Model a drag that reached the end of the file before scrolling
        // back. Only the first endpoint is painted in this viewport.
        state->textSelection.anchor = 0;
        state->textSelection.cursor = len(source);
        TestDraw(stage.win);
        TouchSelectionSnapshot snapshot;
        utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot) &&
                 snapshot.startVisible && !snapshot.endVisible &&
                 snapshot.menuOpen);
        uint32_t copy = 0;
        for (const auto& node : stage.win->accessibility) {
            if (node.info.role == AccessibilityRole::Button &&
                StrEq(node.info.PlatformName(), Tr("Input.Copy"))) {
                copy = node.id;
                break;
            }
        }
        utassert(copy != 0);
        if (copy) {
            utassert(WindowAccessibilityPerform(stage.win, copy,
                                                AccessibilityAction::Default));
            utassert(
                StrEq(TestReadFromClipboard(GetTempArena()), StrTrim(source)));
            utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot) &&
                     !snapshot.menuOpen);
            utassert(WindowSelectionCopy(stage.win));
            utassert(StrEq(TestReadFromClipboard(GetTempArena()), source));
        }
    }
    TestAppFree(stage.app);
}

static void DiffTouchHandleScrollsAndExtendsAtTheViewportEdge() {
    StrBuilder patch;
    patch.Append(StrL("--- /dev/null\n+++ b/file.rs\n@@ -0,0 +1,120 @@\n"));
    for (int i = 0; i < 120; i++) {
        patch.Append(fmt("+fn line%d() {}\n", i));
    }
    PointerStage stage = StagePointer(false, Str(patch.els, len(patch)));
    DiffState* state = stage.host->state.Get(stage.app);
    Bounds row;
    bool found = DiffRunBounds(stage.win, DiffSide::Modified, 0, &row);
    utassert(found);
    if (found) {
        float cell = MeasureText(&stage.win->paint, StrL("f"),
                                 ThemeFontSize(stage.app), 0, false, kFontMono)
                         .w;
        Point word = {row.x + 4.5f * cell, row.CenterY()};
        auto dispatch = [&](PlatformInput event) {
            WindowDispatchInput(stage.win, &event);
            TestDraw(stage.win);
        };
        dispatch(InputLongPress(TouchPhase::Started, word, word));
        dispatch(InputLongPress(TouchPhase::Ended, word, word));
        TouchSelectionSnapshot snapshot;
        bool selected = WindowSelectionTouchSnapshot(stage.win, &snapshot);
        utassert(selected && snapshot.endVisible);
        if (selected && snapshot.endVisible) {
            int anchor = state->textSelection.anchor;
            Bounds knob =
                TouchHandle::KnobBounds(SelectionEdge::End, snapshot.end);
            Point start = {knob.CenterX(), knob.CenterY()};
            Point edge = {start.x, state->selectionViewport.Bottom() + 32.f};
            dispatch(InputTouchDrag(TouchPhase::Started, start, start));
            utassert(stage.win->sel->hasTouchEdgeDrag);
            dispatch(InputTouchDrag(TouchPhase::Moved, start, edge));
            utassert(state->selectionTimer != 0);
            int firstCursor = state->textSelection.cursor;
            float firstOffset = state->listScroll.offset;
            for (int i = 0; i < 8; i++) {
                TestAdvanceClock(stage.app, 20);
                TestDraw(stage.win);
            }
            utassert(state->listScroll.offset > firstOffset);
            utassert(state->textSelection.anchor == anchor);
            utassert(state->textSelection.cursor > firstCursor);
            dispatch(InputTouchDrag(TouchPhase::Ended, start, edge));
            utassert(state->selectionTimer == 0);
            float released = state->listScroll.offset;
            TestAdvanceClock(stage.app, 40);
            TestDraw(stage.win);
            utassertnear(state->listScroll.offset, released);
            utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot) &&
                     snapshot.menuOpen);
        }
    }
    TestAppFree(stage.app);
}

// selection_tests.rs: code copy uses the source bytes, and a double click
// takes the word under the shaped glyph instead of its entire review line.
static void CodeSelectionCopiesCharactersAndWords() {
    PointerStage stage = StagePointer(false);
    DiffState* state = stage.host->state.Get(stage.app);
    Bounds row;
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 1, &row));
    float cell = MeasureText(&stage.win->paint, StrL("f"),
                             ThemeFontSize(stage.app), 0, false, kFontMono)
                     .w;
    auto at = [&](float column) {
        return Point{row.x + column * cell, row.CenterY()};
    };
    TestSimulateMouseDown(stage.win, at(3.1f));
    TestSimulateMouseMove(stage.win, at(6.1f), true);
    TestSimulateMouseUp(stage.win, at(6.1f));
    Arena* a = ArenaNew();
    utassert(StrEq(state->SelectedText(a), "oth"));
    utassert(!state->hasSelection);
    TestSimulateKeystrokes(stage.win, "secondary-c");
    utassert(StrEq(TestReadFromClipboard(a), "oth"));

    // Synchronizing review lines is independent of the pointer selection.
    state->SetSelectedLines(false, {}, nullptr);
    utassert(StrEq(state->SelectedText(a), "oth"));
    state->SetSelectedLines(
        true,
        DiffLineRange::New(state->files[0]->Path(), DiffSide::Modified, 1, 1),
        nullptr);
    utassert(StrEq(state->SelectedText(a), "fn place() {}\n"));
    state->SetSelectedLines(false, {}, nullptr);
    utassert(StrEq(state->SelectedText(a), "oth"));

    // Keyboard review selection explicitly clears the pointer selection.
    TestSimulateKeystrokes(stage.win, "shift-down");
    utassert(StrEq(state->SelectedText(a), "fn place() {}\n"));
    state->SetSelectedLines(false, {}, nullptr);
    utassert(len(state->SelectedText(a)) == 0);

    TestSimulateMouseDown(stage.win, at(4.2f), MouseButton::Left, {}, 2);
    TestSimulateMouseUp(stage.win, at(4.2f), MouseButton::Left, {}, 2);
    utassert(StrEq(state->SelectedText(a), "other"));
    TestSimulateMouseDown(stage.win, at(4.2f), MouseButton::Left, {}, 3);
    TestSimulateMouseUp(stage.win, at(4.2f), MouseButton::Left, {}, 3);
    utassert(StrEq(state->SelectedText(a), "fn other() {}"));

    TestSimulateClick(stage.win, {row.x - 20.f, row.CenterY()});
    utassert(state->hasSelection);
    utassert(StrEq(state->SelectedText(a), "fn other() {}\n"));
    ArenaDelete(a);
    TestAppFree(stage.app);
}

// selection_tests.rs: Diff selects the same word as Base in RTL and Korean.
static void DiffDoubleClickSelectsRtlAndKoreanWords() {
    const Str patch = StrL(
        "diff --git a/words b/words\n"
        "--- /dev/null\n"
        "+++ b/words\n"
        "@@ -0,0 +1,3 @@\n"
        "+שָׁלוֹם\n"
        "+مَرْحَبًا\n"
        "+안녕하세요\n");
    PointerStage stage = StagePointer(false, patch);
    DiffState* state = stage.host->state.Get(stage.app);
    const Str words[] = {StrL("שָׁלוֹם"), StrL("مَرْحَبًا"), StrL("안녕하세요")};
    Arena* a = ArenaNew();
    for (int i = 0; i < dimofi(words); i++) {
        Bounds row{};
        utassert(DiffRunBounds(stage.win, DiffSide::Modified, i, &row));
        Point hit{row.CenterX(), row.CenterY()};
        TestSimulateMouseDown(stage.win, hit, MouseButton::Left, {}, 2);
        TestSimulateMouseUp(stage.win, hit, MouseButton::Left, {}, 2);
        utassert(StrEq(state->SelectedText(a), words[i]));
    }
    ArenaDelete(a);
    TestAppFree(stage.app);
}

// text_selection.rs shift_click_after_a_double_click_extends_by_words.
static void DiffShiftClickKeepsTheSelectedWordOrLineUnit() {
    PointerStage stage = StagePointer(false, StrL("diff --git a/words b/words\n"
                                                  "--- /dev/null\n"
                                                  "+++ b/words\n"
                                                  "@@ -0,0 +1,2 @@\n"
                                                  "+one two three\n"
                                                  "+second line\n"));
    auto* state = stage.host->state.Get(stage.app);
    Bounds first, second;
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 0, &first));
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 1, &second));
    float cell = MeasureText(&stage.win->paint, StrL("o"),
                             ThemeFontSize(stage.app), 0, false, kFontMono)
                     .w;
    auto at = [&](Bounds row, float column) {
        return Point{row.x + column * cell, row.CenterY()};
    };
    auto click = [&](Point p, bool shift, int count) {
        Modifiers modifiers;
        modifiers.shift = shift;
        TestSimulateMouseDown(stage.win, p, MouseButton::Left, modifiers,
                              count);
        TestSimulateMouseUp(stage.win, p, MouseButton::Left, modifiers, count);
    };
    Arena* a = ArenaNew();
    click(at(first, 5.1f), false, 2);
    utassert(StrEq(state->SelectedText(a), "two"));
    click(at(first, 9.1f), true, 1);
    utassert(StrEq(state->SelectedText(a), "two three"));
    click(at(first, 1.1f), true, 1);
    utassert(StrEq(state->SelectedText(a), "one two"));

    click(at(first, 5.1f), false, 3);
    click(at(second, 3.1f), true, 1);
    utassert(StrEq(state->SelectedText(a), "one two three\nsecond line"));
    TestSimulateKeystrokes(stage.win, "secondary-c");
    utassert(StrEq(TestReadFromClipboard(a), "one two three\nsecond line"));

    TestSimulateMouseDown(stage.win, at(first, 5.1f));
    TestSimulateMouseMove(stage.win, at(first, 9.1f), true);
    TestSimulateMouseUp(stage.win, at(first, 9.1f));
    utassert(StrEq(state->SelectedText(a), "wo t"));
    ArenaDelete(a);
    TestAppFree(stage.app);
}

// selection.rs line_distance checks the line band, then the vertical
// distance to its center, even when the pointer is past the text.
static void DiffDragPrefersTheClosestLineCenter() {
    PointerStage stage = StagePointer(false, StrL("--- /dev/null\n"
                                                  "+++ b/words\n"
                                                  "@@ -0,0 +1,3 @@\n"
                                                  "+anchor\n"
                                                  "+second\n"
                                                  "+third line\n"));
    auto* state = stage.host->state.Get(stage.app);
    Bounds first, third;
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 0, &first));
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 2, &third));
    Point start{first.CenterX(), first.CenterY()};
    Point end{third.Right() + 40, third.CenterY()};
    TestSimulateMouseDown(stage.win, start, MouseButton::Left, {}, 3);
    // Model a tall wrapped run above the pointer and a short clipped run
    // below it. The second line has the nearer edge but the third line has
    // the nearer center.
    for (auto& run : state->codeRuns) {
        if (run.side != DiffSide::Modified) continue;
        if (run.line == 1) {
            run.visible.y = end.y - 40;
            run.visible.h = 39;
        } else if (run.line == 2) {
            run.visible.y = end.y + 4;
            run.visible.h = 6;
        }
    }
    TestSimulateMouseMove(stage.win, end, true);
    TestSimulateMouseUp(stage.win, end, MouseButton::Left, {}, 3);
    Arena* a = ArenaNew();
    utassert(StrEq(state->SelectedText(a), "anchor\nsecond\nthird line"));
    TestSimulateKeystrokes(stage.win, "secondary-c");
    utassert(StrEq(TestReadFromClipboard(a), "anchor\nsecond\nthird line"));
    ArenaDelete(a);
    TestAppFree(stage.app);
}

static PointerStage StageTwoFiles(Bounds (&rows)[2]) {
    PointerStage stage = StagePointer(false, StrL("diff --git a/a.txt b/a.txt\n"
                                                  "--- /dev/null\n"
                                                  "+++ b/a.txt\n"
                                                  "@@ -0,0 +1 @@\n"
                                                  "+alpha bridge\n"
                                                  "diff --git a/b.txt b/b.txt\n"
                                                  "--- /dev/null\n"
                                                  "+++ b/b.txt\n"
                                                  "@@ -0,0 +1 @@\n"
                                                  "+bravo bridge\n"));
    auto* state = stage.host->state.Get(stage.app);
    for (const DiffCodeRunGeometry& run : state->codeRuns) {
        if (run.side == DiffSide::Modified && run.line == 0 && run.file >= 0 &&
            run.file < dimofi(rows)) {
            rows[run.file] = run.visible;
        }
    }
    utassert(rows[0].w > 0 && rows[1].w > 0);
    return stage;
}

// selection.rs selected_source_range requires endpoints in the same file.
static void DiffDragAcrossFilesKeepsTheAnchorWithoutCopyingTheWrongFile() {
    Bounds rows[2] = {};
    PointerStage stage = StageTwoFiles(rows);
    auto* state = stage.host->state.Get(stage.app);
    float cell = MeasureText(&stage.win->paint, StrL("a"),
                             ThemeFontSize(stage.app), 0, false, kFontMono)
                     .w;
    Point anchor = {rows[0].x + 0.1f, rows[0].CenterY()};
    Point inFile = {rows[0].x + cell * 4.1f, rows[0].CenterY()};
    Point otherFile = {rows[1].x + cell * 4.1f, rows[1].CenterY()};
    Arena* a = ArenaNew();
    TestSimulateMouseDown(stage.win, anchor);
    TestSimulateMouseMove(stage.win, inFile, true);
    utassert(StrEq(state->SelectedText(a), "alph"));
    TestSimulateMouseMove(stage.win, otherFile, true);
    utassert(state->textSelection.file == 0 && state->textSelection
                                                       .cursorFile == 1);
    utassert(len(state->SelectedText(a)) == 0);
    TestSimulateMouseMove(stage.win, inFile, true);
    TestSimulateMouseUp(stage.win, inFile);
    utassert(StrEq(state->SelectedText(a), "alph"));

    Modifiers shift;
    shift.shift = true;
    TestSimulateMouseDown(stage.win, otherFile, MouseButton::Left, shift);
    TestSimulateMouseUp(stage.win, otherFile, MouseButton::Left, shift);
    utassert(state->textSelection.file == 0 && state->textSelection
                                                       .cursorFile == 1);
    utassert(len(state->SelectedText(a)) == 0);
    ArenaDelete(a);
    TestAppFree(stage.app);
}

static void DiffTouchHandlesKeepBothEndpointsAcrossFiles() {
    Bounds rows[2] = {};
    PointerStage stage = StageTwoFiles(rows);
    float cell = MeasureText(&stage.win->paint, StrL("a"),
                             ThemeFontSize(stage.app), 0, false, kFontMono)
                     .w;
    auto gesture = [&](PlatformInput input) {
        WindowDispatchInput(stage.win, &input);
        TestDraw(stage.win);
    };
    auto knob = [](SelectionEdge edge, Bounds caret) {
        Bounds handle = TouchHandle::KnobBounds(edge, caret);
        return Point{handle.CenterX(), handle.CenterY()};
    };
    auto moveTo = [](Point finger, Bounds caret, Point target) {
        return Point{finger.x + target.x - caret.CenterX(),
                     finger.y + target.y - caret.CenterY()};
    };
    Point word = {rows[0].x + cell * 2.1f, rows[0].CenterY()};
    gesture(InputLongPress(TouchPhase::Started, word, word));
    gesture(InputLongPress(TouchPhase::Ended, word, word));
    TouchSelectionSnapshot snapshot;
    if (!WindowSelectionTouchSnapshot(stage.win, &snapshot)) {
        utassert(false);
        TestAppFree(stage.app);
        return;
    }
    Point finger = knob(SelectionEdge::Start, snapshot.start);
    Point across = moveTo(finger, snapshot.start,
                          {rows[1].x + cell * 3.1f, rows[1].CenterY()});
    gesture(InputTouchDrag(TouchPhase::Started, finger, finger));
    gesture(InputTouchDrag(TouchPhase::Moved, finger, across));
    utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot) &&
             snapshot.startVisible && snapshot.endVisible &&
             snapshot.hasDragging && snapshot.dragging == SelectionEdge::End);
    gesture(InputTouchDrag(TouchPhase::Ended, finger, across));
    utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot) &&
             !snapshot.menuOpen && !snapshot.hasDragging);
    utassert(snapshot.start.CenterY() < snapshot.end.CenterY());
    char copy[64];
    utassert(TextSelection::SelectedText(stage.win, stage.app, copy,
                                         sizeof(copy)) == 0);

    finger = knob(SelectionEdge::End, snapshot.end);
    Point back = moveTo(finger, snapshot.end, word);
    gesture(InputTouchDrag(TouchPhase::Started, finger, finger));
    gesture(InputTouchDrag(TouchPhase::Moved, finger, back));
    utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot) &&
             snapshot.hasDragging && snapshot.dragging == SelectionEdge::Start);
    gesture(InputTouchDrag(TouchPhase::Ended, finger, back));
    utassert(WindowSelectionTouchSnapshot(stage.win, &snapshot) &&
             snapshot.menuOpen);
    int count =
        TextSelection::SelectedText(stage.win, stage.app, copy, sizeof(copy));
    utassert(StrEq(Str(copy, count), "pha"));
    TestAppFree(stage.app);
}

static void SplitCodeSelectionKeepsTheSourceSideAndTabs() {
    PointerStage stage = StagePointer(false,
                                      StrL("--- a/file.txt\n+++ b/file.txt\n"
                                           "@@ -1,2 +1,2 @@\n"
                                           "-before\n"
                                           "+\t\xcf\x80 new\n"
                                           " tail\n"),
                                      DiffMode::Split);
    DiffState* state = stage.host->state.Get(stage.app);
    Bounds oldLine, newLine;
    utassert(DiffRunBounds(stage.win, DiffSide::Original, 0, &oldLine));
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 0, &newLine));
    Point at = {newLine.Right() - 2.f, newLine.CenterY()};
    Point otherSide = {oldLine.CenterX(), oldLine.CenterY()};
    TestSimulateMouseDown(stage.win, at, MouseButton::Left, {}, 3);
    TestSimulateMouseMove(stage.win, otherSide, true);
    TestSimulateMouseUp(stage.win, otherSide, MouseButton::Left, {}, 3);
    Arena* a = ArenaNew();
    utassert(StrEq(state->SelectedText(a), "\t\xcf\x80 new"));
    bool accessibleSource = false;
    for (const AccessibilityNode& node : stage.win->accessibility) {
        if (node.info.role == AccessibilityRole::Label &&
            StrEq(node.info.value, "\t\xcf\x80 new")) {
            accessibleSource = len(node.info.description) > 0 &&
                               StrEq(node.info.PlatformName(), node.info.value);
            break;
        }
    }
    utassert(accessibleSource);
    ArenaDelete(a);
    TestAppFree(stage.app);
}

// Rust's unmodified arrows only scroll. Shift keeps the review anchor while
// the cursor moves.
static void DiffKeyboardSelectsAndExtendsSourceLines() {
    PointerStage stage = StagePointer(false);
    DiffState* state = stage.host->state.Get(stage.app);
    TestFocus(stage.win, state->focus);
    TestSimulateKeystrokes(stage.win, "down");
    utassert(!state->HasSelectedLines());
    TestSimulateKeystrokes(stage.win, "shift-down");
    utassert(state->HasSelectedLines() && state->SelectedLines().start == 1 &&
             state->SelectedLines().end == 1);
    TestSimulateKeystrokes(stage.win, "shift-down");
    utassert(state->SelectedLines().start == 1 && state->SelectedLines()
                                                          .end == 2);
    TestSimulateKeystrokes(stage.win, "down");
    utassert(state->SelectedLines().start == 1 && state->SelectedLines()
                                                          .end == 2);
    TestSimulateKeystrokes(stage.win, "shift-up");
    utassert(state->SelectedLines().start == 1 && state->SelectedLines()
                                                          .end == 1);
    TestSimulateKeystrokes(stage.win, "secondary-a");
    utassert(state->SelectedLines().start == 1 && state->SelectedLines()
                                                          .end == 2);
    TestSimulateKeystrokes(stage.win, "secondary-c");
    Arena* a = ArenaNew();
    utassert(StrEq(TestReadFromClipboard(a), "fn place() {}\nfn other() {}\n"));
    ArenaDelete(a);
    TestAppFree(stage.app);
}

static void DiffKeyboardScrollsBothAxesAndReachesEitherEnd() {
    App* app = nullptr;
    Window* win = nullptr;
    DiffState* state = nullptr;
    OpenLongDiff(&app, &win, &state);
    TestFocus(win, state->focus);
    TestSimulateKeystrokes(win, "down");
    utassert(TestNear(state->listScroll.offset, 24.f));
    TestSimulateKeystrokes(win, "up");
    utassert(TestNear(state->listScroll.offset, 0.f));
    TestSimulateKeystrokes(win, "pagedown");
    utassert(
        TestNear(state->listScroll.offset, state->listScroll.viewport * .9f));
    TestSimulateKeystrokes(win, "pageup");
    utassert(TestNear(state->listScroll.offset, 0.f));
    TestSimulateKeystrokes(win, "end");
    TestDraw(win);
    utassert(
        TestNear(state->listScroll.offset,
                 state->listScroll.contentSize - state->listScroll.viewport));
    TestSimulateKeystrokes(win, "home");
    utassert(TestNear(state->listScroll.offset, 0.f));
    utassert(!state->HasSelectedLines());
    TestAppFree(app);

    app = TestAppNew();
    Init(app);
    auto view = LongLineDiff(app, DiffMode::Split);
    state = view.Get(app)->state.Get(app);
    win = TestWindowOpen(app, view, 360, 180);
    TestDraw(win);
    TestFocus(win, state->focus);
    utassert(state->horizontalScrollMax > 48.f);
    TestSimulateKeystrokes(win, "right");
    utassert(TestNear(state->horizontalScrollX, 48.f));
    TestSimulateKeystrokes(win, "left");
    utassert(TestNear(state->horizontalScrollX, 0.f));
    TestAppFree(app);
}

static void DiffMeasuresWrappedLinesAndChangingAnnotations() {
    StrBuilder patch;
    patch.Append(StrL("--- a/file.txt\n+++ b/file.txt\n@@ -1 +1,2 @@\n+"));
    for (int i = 0; i < 44; i++) patch.Append(StrL("word "));
    patch.Append(StrL("\n tail\n"));
    PointerStage stage = StagePointer(false, Str(patch.els, len(patch)));
    Bounds initial, wrapped, annotated;
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 1, &initial));
    stage.host->softWrap = true;
    TestDraw(stage.win);
    TestRunUntilParked(stage.app);
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 1, &wrapped));
    utassert(wrapped.y > initial.y + 24.f);
    stage.host->annotation = DiffAnnotation::Line(
        StrL("note"),
        DiffLinePosition::New(StrL("file.txt"), DiffSide::Modified, 1));
    stage.host->annotationHeight = 48.f;
    TestDraw(stage.win);
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 1, &annotated));
    // The card adds its padding and its two borders to the content.
    utassertnear(annotated.y, wrapped.y + 48.f + 26.f);
    stage.host->annotationHeight = 24.f;
    TestDraw(stage.win);
    utassert(DiffRunBounds(stage.win, DiffSide::Modified, 1, &annotated));
    utassertnear(annotated.y, wrapped.y + 24.f + 26.f);
    TestAppFree(stage.app);
}

// header_tests.rs `Annotated`: a one-line change whose cards fill the width
// they are given.
struct AnnotatedDiff {
    Entity<DiffState> state;
    DiffAnnotation annotations[2];
    int count = 1;
    Bounds content[2];
    bool painted[2] = {};
    // Where the cards sat from left to right: one paint pass may visit a card
    // more than once, so a repeated card is one at another place.
    float minX = 1e9f;
    float maxX = -1e9f;

    static El* Card(Ctx* cx, const DiffAnnotation* ann, void* user) {
        auto* self = static_cast<AnnotatedDiff*>(user);
        int at = StrEq(ann->Id(), "second") ? 1 : 0;
        El* card = Div(cx->a)->W(kFill)->H(10)->BoundsOut(&self->content[at]);
        card->prePaint = [](PaintCtx*, El* el, void* user) {
            auto* self = static_cast<AnnotatedDiff*>(user);
            self->painted[el->Bounds().y == self->content[1].y] = true;
            self->minX = std::min(self->minX, el->x);
            self->maxX = std::max(self->maxX, el->x);
        };
        card->customUser = self;
        return card;
    }
    static El* Render(AnnotatedDiff* self, Ctx* cx) {
        self->painted[0] = self->painted[1] = false;
        self->minX = 1e9f;
        self->maxX = -1e9f;
        return Div(cx->a)->W(600)->H(400)->Child(
            Diff::New(cx, self->state)
                ->Annotations(self->annotations, self->count)
                ->RenderAnnotation(&AnnotatedDiff::Card, self)
                ->IntoEl());
    }
};

static Entity<AnnotatedDiff> AnnotateDiff(App* app, DiffMode mode, Str patch) {
    auto view = EntityNew<AnnotatedDiff>(app);
    auto* self = view.Get(app);
    self->state = EntityNew<DiffState>(app);
    DiffState* state = self->state.Get(app);
    state->Bind(app, self->state);
    Vec<DiffFile*> files;
    DiffParseError error = {};
    utassert(DiffFile::Parse(patch, &files, &error));
    state->WithMode(mode);
    state->SetFiles(files.els, len(files), nullptr);
    VecReset(files);
    return view;
}

// Two cards on one line, and two under the file header, share the border
// between them.
static void NeighboringAnnotationCardsShareOneBorder() {
    for (bool onFile : {false, true}) {
        App* app = TestAppNew();
        Init(app);
        auto view =
            AnnotateDiff(app, DiffMode::Unified,
                         StrL("--- a/file.rs\n+++ b/file.rs\n@@ -1 +1 @@\n"
                              "-let value = 1;\n+let value = 2;\n"));
        AnnotatedDiff* self = view.Get(app);
        auto at = DiffLinePosition::New(StrL("file.rs"), DiffSide::Modified, 1);
        self->count = 2;
        for (int i = 0; i < 2; i++) {
            Str id = i ? StrL("second") : StrL("first");
            self->annotations[i] =
                onFile ? DiffAnnotation::File(id, StrL("file.rs"))
                       : DiffAnnotation::Line(id, at);
        }
        Window* win = TestWindowOpen(app, view, 600, 400);
        for (int i = 0; i < 3; i++) TestDraw(win);
        utassert(self->painted[0] && self->painted[1]);
        utassertnear(self->content[1].y - self->content[0].Bottom(),
                     12.f + 1.f + 12.f);
        TestAppFree(app);
    }
}

// The width of the card content on `side`'s line 1 of a one-line change.
static float AnnotationCardWidth(DiffMode mode, DiffSide side, bool fullWidth) {
    App* app = TestAppNew();
    Init(app);
    auto view = AnnotateDiff(app, mode,
                             StrL("--- a/file.rs\n+++ b/file.rs\n@@ -1 +1 @@\n"
                                  "-let value = 1;\n+let value = 2;\n"));
    AnnotatedDiff* self = view.Get(app);
    self->annotations[0] = DiffAnnotation::Line(
        StrL("note"), DiffLinePosition::New(StrL("file.rs"), side, 1));
    if (fullWidth) self->annotations[0] = self->annotations[0].FullWidth();
    utassert(self->annotations[0].IsFullWidth() == fullWidth);
    Window* win = TestWindowOpen(app, view, 600, 400);
    for (int i = 0; i < 3; i++) TestDraw(win);
    utassert(self->painted[0]);
    float width = self->content[0].w;
    TestAppFree(app);
    return width;
}

// header_tests.rs a_full_width_annotation_spans_both_split_columns.
static void AFullWidthAnnotationSpansBothSplitColumns() {
    for (DiffSide side : {DiffSide::Original, DiffSide::Modified}) {
        utassert(AnnotationCardWidth(DiffMode::Split, side, false) < 300.f);
        utassert(AnnotationCardWidth(DiffMode::Split, side, true) > 500.f);
    }
    // Unified mode has one column: the same width either way.
    utassertnear(
        AnnotationCardWidth(DiffMode::Unified, DiffSide::Modified, false),
        AnnotationCardWidth(DiffMode::Unified, DiffSide::Modified, true));
}

// header_tests.rs a_full_width_annotation_is_shown_once_in_split_mode.
static void AFullWidthAnnotationIsShownOnceInSplitMode() {
    App* app = TestAppNew();
    Init(app);
    // An unchanged line has a row on both sides; the card is not repeated.
    auto view = AnnotateDiff(app, DiffMode::Split,
                             StrL("--- a/file.rs\n+++ b/file.rs\n"
                                  "@@ -1,2 +1,2 @@\n same\n-old\n+new\n"));
    AnnotatedDiff* self = view.Get(app);
    self->annotations[0] =
        DiffAnnotation::Line(
            StrL("note"),
            DiffLinePosition::New(StrL("file.rs"), DiffSide::Modified, 1))
            .FullWidth();
    Window* win = TestWindowOpen(app, view, 600, 400);
    for (int i = 0; i < 3; i++) TestDraw(win);
    utassert(self->painted[0]);
    utassertnear(self->minX, self->maxX);
    TestAppFree(app);
}

// DiffHunkSeparator::None: a hunk row takes no room, so the first code line
// follows the file header.
struct HunkSeparatorView {
    Entity<DiffState> state;
    DiffHunkSeparator separator = DiffHunkSeparator::Metadata;
    static El* Render(HunkSeparatorView* self, Ctx* cx) {
        return Div(cx->a)->W(600)->H(400)->Child(
            Diff::New(cx, self->state)
                ->HunkSeparator(self->separator)
                ->IntoEl());
    }
};

static void AHunkSeparatorOfNoneTakesNoRoom() {
    App* app = TestAppNew();
    Init(app);
    auto view = EntityNew<HunkSeparatorView>(app);
    auto* self = view.Get(app);
    self->state = EntityNew<DiffState>(app);
    DiffState* state = self->state.Get(app);
    state->Bind(app, self->state);
    Vec<DiffFile*> files;
    DiffParseError error = {};
    utassert(DiffFile::Parse(StrL("--- a/file.rs\n+++ b/file.rs\n"
                                  "@@ -1 +1 @@\n-one\n+two\n"
                                  "@@ -9 +9 @@\n-three\n+four\n"),
                             &files, &error));
    state->SetFiles(files.els, len(files), nullptr);
    VecReset(files);
    Window* win = TestWindowOpen(app, view, 600, 400);
    Bounds first, second;
    for (int i = 0; i < 3; i++) TestDraw(win);
    utassert(DiffRunBounds(win, DiffSide::Modified, 0, &first));
    utassert(DiffRunBounds(win, DiffSide::Modified, 1, &second));
    float metadata = second.y - first.y;
    self->separator = DiffHunkSeparator::None;
    AppInvalidate(win);
    for (int i = 0; i < 3; i++) TestDraw(win);
    Bounds bareFirst, bareSecond;
    utassert(DiffRunBounds(win, DiffSide::Modified, 0, &bareFirst));
    utassert(DiffRunBounds(win, DiffSide::Modified, 1, &bareSecond));
    // Between the two lines there is one removed line and no marker.
    utassertnear(bareSecond.y - bareFirst.y, 2.f * metadata / 3.f);
    TestAppFree(app);
}

static void AnnotationButtonPassesTheSelectedRange() {
    PointerStage stage = StagePointer(false);
    PointerHost* host = stage.host;
    DiffState* state = host->state.Get(stage.app);
    host->enableAddAnnotation = true;
    state->SetSelectedLines(
        true, DiffLineRange::New(StrL("file.rs"), DiffSide::Modified, 1, 2),
        nullptr);
    TestDraw(stage.win);
    const AccessibilityNode* button = nullptr;
    for (const auto& node : stage.win->accessibility) {
        if (node.info.role == AccessibilityRole::Button &&
            StrEq(node.info.label, "Add annotation to line 2")) {
            button = &node;
            break;
        }
    }
    utassert(button);
    if (button) {
        Point at = {button->bounds.CenterX(), button->bounds.CenterY()};
        TestSimulateClick(stage.win, at);
        utassert(host->annotationPresses == 1 &&
                 host->annotationRange.start == 1 &&
                 host->annotationRange.end == 2 &&
                 host->annotationRange.side == DiffSide::Modified);
        utassert(state->HasSelectedLines() && state->SelectedLines()
                                                      .start == 1);
    }
    // A second press on the same selected line, after the next frame,
    // still annotates the whole range.
    TestDraw(stage.win);
    button = nullptr;
    for (const auto& node : stage.win->accessibility) {
        if (node.info.role == AccessibilityRole::Button &&
            StrEq(node.info.label, "Add annotation to line 2")) {
            button = &node;
            break;
        }
    }
    utassert(button);
    if (button) {
        Point at = {button->bounds.CenterX(), button->bounds.CenterY()};
        TestSimulateClick(stage.win, at);
        utassert(host->annotationPresses == 2 &&
                 host->annotationRange.start == 1 &&
                 host->annotationRange.end == 2);
        utassert(state->HasSelectedLines());
    }
    TestAppFree(stage.app);
}

static bool HeardHit(const PointerHost::Heard& heard, size_t line, int offset,
                     const char* text, bool platform) {
    return heard.has && heard.line == line && heard.offset == offset &&
           StrEq(heard.text, text) && heard.platform == platform;
}

// pointer_tests.rs text_hover_reports_the_character_and_only_changes.
static void TextHoverReportsTheCharacterAndOnlyChanges() {
    PointerStage stage = StagePointer(true);
    Point onText, pastEnd;
    utassert(PointerPoints(stage.win, 1, 1, &onText, &pastEnd));
    TestSimulateMouseMove(stage.win, onText);
    // The same character again says nothing new.
    TestSimulateMouseMove(stage.win, onText);
    TestSimulateMouseMove(stage.win, pastEnd);
    PointerHost* host = stage.host;
    utassert(host->hoveredCount == 2);
    utassert(HeardHit(host->hovered[0], 2, 0, "fn other() {}", false));
    // Past the line's end is over no character, not the nearest one.
    utassert(!host->hovered[1].has && !host->hovered[1].platform);
    TestAppFree(stage.app);
}

// Hit a later syntax run after a source tab expands to four display columns.
static void TextHitsUsePaintedSyntaxRunsAndSourceOffsets() {
    PointerStage stage =
        StagePointer(true, StrL("--- a/file.rs\n+++ b/file.rs\n@@ -1 +1 @@\n"
                                "-\tlet result = 23;\n+\tlet result = 44;\n"));
    TestRunUntilParked(stage.app);
    auto* state = stage.host->state.Get(stage.app);
    Point point;
    bool found = false;
    for (const auto& run : state->codeRuns) {
        if (run.side != DiffSide::Modified || !run.layout ||
            !StrEq(run.text, StrL("44")))
            continue;
        Vec<TextGlyphBox> glyphs;
        if (!TextGlyphBoxes(run.layout, run.text, &glyphs)) continue;
        point = {run.bounds.x + (glyphs[0].left + glyphs[0].right) * 0.5f,
                 run.visible.CenterY()};
        found = true;
        break;
    }
    utassert(found);
    if (found) {
        TestSimulateMouseMove(stage.win, point);
        utassert(stage.host->hoveredCount == 1);
        utassert(HeardHit(stage.host->hovered[0], 1, 14, "\tlet result = 44;",
                          false));
        TestSimulateClick(stage.win, point);
        utassert(stage.host->textClickCount == 1 && stage.host->textClicks[0]
                                                            .offset == 14);
    }
    TestAppFree(stage.app);
}

// pointer_tests.rs a_modifier_alone_reports_the_character_again.
static void AModifierAloneReportsTheCharacterAgain() {
    PointerStage stage = StagePointer(true);
    Point onText, pastEnd;
    utassert(PointerPoints(stage.win, 0, 1, &onText, &pastEnd));
    DiffState* state = stage.host->state.Get(stage.app);
    TestFocus(stage.win, state->focus);
    TestDraw(stage.win);

    TestSimulateMouseMove(stage.win, onText);
    Modifiers command;
    command.platform = true;
    TestSimulateModifiersChange(stage.win, command);
    PointerHost* host = stage.host;
    utassert(host->hoveredCount == 2);
    utassert(HeardHit(host->hovered[0], 1, 0, "fn place() {}", false));
    utassert(HeardHit(host->hovered[1], 1, 0, "fn place() {}", true));
    TestAppFree(stage.app);
}

// Rust dispatches source clicks after a pointer move of up to three DIPs.
static void AShortMoveAcrossACaretBoundaryStillDispatchesTheClick() {
    PointerStage stage = StagePointer(true);
    DiffState* state = stage.host->state.Get(stage.app);
    Point down = {};
    Point up = {};
    bool found = false;
    for (const auto& run : state->codeRuns) {
        if (run.side != DiffSide::Modified || run.line != 1 || !run.layout)
            continue;
        float y = run.visible.CenterY();
        for (float x = run.visible.x + 1.f; x + 1.f < run.visible.Right();
             x += 1.f) {
            float local = x - run.bounds.x;
            float localY = y - run.bounds.y;
            if (TextLayoutHitPoint(run.layout, run.text, local, localY) ==
                TextLayoutHitPoint(run.layout, run.text, local + 1.f, localY))
                continue;
            down = {x, y};
            up = {x + 1.f, y};
            found = true;
            break;
        }
        if (found) break;
    }
    utassert(found);
    if (found) {
        TestSimulateMouseDown(stage.win, down);
        TestSimulateMouseMove(stage.win, up, true);
        TestSimulateMouseUp(stage.win, up);
        utassert(state->textSelection.HasSourceRange());
        utassert(stage.host->textClickCount == 1);
        utassert(stage.host->lineClickCount == 0);

        uint32_t nodeId = 0;
        for (const auto& node : stage.win->accessibility) {
            if (node.info.role == AccessibilityRole::Label &&
                StrEq(node.info.value, "fn other() {}")) {
                nodeId = node.id;
                break;
            }
        }
        utassert(nodeId != 0);
        if (nodeId) {
            utassert(WindowAccessibilityPerform(stage.win, nodeId,
                                                AccessibilityAction::Default));
            utassert(stage.host->textClickCount == 1);
            utassert(stage.host->lineClickCount == 1);
        }
    }
    TestAppFree(stage.app);
}

// pointer_tests.rs a_claimed_text_click_keeps_the_line_handler_quiet.
static void AClaimedTextClickKeepsTheLineHandlerQuiet() {
    PointerStage stage = StagePointer(true);
    Point onText, pastEnd;
    utassert(PointerPoints(stage.win, 1, 1, &onText, &pastEnd));
    Modifiers command;
    command.platform = true;
    TestSimulateClick(stage.win, onText, command);
    PointerHost* host = stage.host;
    utassert(host->textClickCount == 1 && host->textClicks[0].line == 2 &&
             host->textClicks[0].offset == 0);
    utassert(host->lineClickCount == 0);

    // Off the text there is no character to claim: the line still hears it.
    TestSimulateClick(stage.win, pastEnd);
    utassert(host->textClickCount == 1);
    TestAppFree(stage.app);
}

// pointer_tests.rs an_unclaimed_text_click_falls_through_to_the_line.
static void AnUnclaimedTextClickFallsThroughToTheLine() {
    PointerStage stage = StagePointer(false);
    Point onText, pastEnd;
    utassert(PointerPoints(stage.win, 1, 1, &onText, &pastEnd));
    TestSimulateClick(stage.win, onText);
    PointerHost* host = stage.host;
    utassert(host->textClickCount == 1 && host->textClicks[0].line == 2 &&
             host->textClicks[0].offset == 0);
    utassert(host->lineClickCount == 1 && host->lineClicks[0] == 2);
    TestAppFree(stage.app);
}

static void DiffPointerReportsLargeLineNumbers() {
    constexpr size_t line = SIZE_MAX - 1;
    PointerStage stage = StagePointer(
        false,
        fmt("--- a/file.rs\n+++ b/file.rs\n@@ -%zu +%zu @@\n-old\n+new\n", line,
            line));
    Point onText{}, pastEnd{};
    utassert(PointerPoints(stage.win, 0, 1, &onText, &pastEnd));
    TestSimulateClick(stage.win, onText);
    PointerHost* host = stage.host;
    utassert(host->textClickCount == 1 && host->textClicks[0].line == line);
    utassert(host->lineClickCount == 1 && host->lineClicks[0] == line);
    TestAppFree(stage.app);
}

// pointer_tests.rs has_line_counts_folded_lines_but_not_absent_ones. The
// fixture is one full-context hunk, as document::fixture writes it.
static void HasLineCountsFoldedLinesButNotAbsentOnes() {
    DiffFix fix;
    StrBuilder patch;
    patch.Append(StrL("--- a/long.txt\n+++ b/long.txt\n@@ -1,200 +1,200 @@\n"));
    patch.Append(StrL("-line 0\n+first\n"));
    for (int i = 1; i < 200; i++) patch.Append(fmt(" line %d\n", i));
    utassert(fix.LoadStr(Str(patch.els, len(patch))));
    DiffState* state = fix.state;
    DiffLinePosition distant =
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 150);
    int ix = state->FileAt(0)->LineIndex(DiffSide::Modified, 150);
    bool shown = false;
    for (int i = 0; i < state->RowCount(); i++) {
        const DiffRow& row = state->Rows()[i];
        if (row.kind == DiffRowKind::Code && row.modified == ix) shown = true;
    }
    // Far from the change, the line is folded.
    utassert(ix >= 0 && !shown);
    utassert(state->HasLine(distant));
    utassert(!state->HasLine(
        DiffLinePosition::New(StrL("long.txt"), DiffSide::Modified, 9000)));
    utassert(!state->HasLine(
        DiffLinePosition::New(StrL("other.txt"), DiffSide::Modified, 1)));
}

static void ExpandingContextKeepsTheTopSourceLine() {
    DiffFix fix;
    StrBuilder patch;
    patch
        .Append(StrL("--- a/anchor.txt\n+++ b/anchor.txt\n"
                     "@@ -1,30 +1,30 @@\n-before\n+after\n"));
    for (int i = 0; i < 28; i++) patch.Append(StrL(" context\n"));
    patch.Append(StrL("-old end\n+new end\n"));
    utassert(fix.LoadStr(Str(patch.els, len(patch))));
    DiffState* state = fix.state;
    int top = len(state->rows) - 1;
    if (top < 0) return;
    const DiffRow& before = state->rows[top];
    utassert(before.kind == DiffRowKind::Code && before.modified == 29);
    state->listScroll.offset = top * 24.f + 1.f;
    state->listScroll.pending = false;
    state->SetContextLines(false, 0, &fix.cx);
    int after = state->listScroll.pendingIx;
    utassert(state->listScroll.pending && after > top &&
             after < len(state->rows));
    if (after >= 0 && after < len(state->rows)) {
        utassert(state->rows[after].modified == 29);
        utassert(state->listScroll.pendingStrategy == ScrollStrategy::Start);
    }
}

// diff/tests.rs expanding_context_below_the_top_keeps_the_scroll_position.
static void ExpandingContextBelowTheTopKeepsTheScrollPosition() {
    DiffFix fix;
    StrBuilder patch;
    patch
        .Append(StrL("--- a/review.txt\n+++ b/review.txt\n"
                     "@@ -1,30 +1,30 @@\n"));
    for (int line = 1; line <= 30; line++) {
        if (line == 15) {
            patch.Append(StrL("-line 15\n+changed 15\n"));
        } else {
            patch.Append(fmt(" line %d\n", line));
        }
    }
    utassert(fix.LoadStr(Str(patch.els, len(patch))));
    DiffState* state = fix.state;
    state->SetContextLines(true, 1, &fix.cx);
    utassert(state->listScroll.offset == 0.f);
    state->ExpandUnchanged(&fix.cx);
    utassert(state->listScroll.offset == 0.f);
    utassert(!state->listScroll.pending || state->listScroll.pendingIx == 0);

    state->listScroll.offset = 2.f * 24.f + 3.f;
    state->listScroll.pending = false;
    state->SetContextLines(true, 20, &fix.cx);
    utassert(state->listScroll.offset == 2.f * 24.f + 3.f);
    utassert(!state->listScroll.pending);
}

static void ReplacingTheVisibleDiffFileKeepsTheReleasedFileAlive() {
    PointerStage stage = StagePointer(false);
    DiffState* state = stage.host->state.Get(stage.app);
    DiffFile* original = state->FileAt(0);
    Vec<DiffFile*> released = state->TakeFiles();
    int count = -1;
    state->Files(&count);
    utassert(count == 0);
    utassert(len(released) == 1 && released[0] == original);
    if (len(released)) {
        DiffFile* replacement = DiffFile::Unchanged(StrL("reference.rs"),
                                                    StrL("let reference = 1;"));
        state->SetFiles(&replacement, 1, nullptr);
        TestDraw(stage.win);
        utassert(StrEq(state->FileAt(0)->Path(), "reference.rs"));
        state->SetFiles(released.els, len(released), nullptr);
        TestDraw(stage.win);
        utassert(StrEq(state->FileAt(0)->Path(), "file.rs"));
    }
    TestAppFree(stage.app);
}

// decoration_tests.rs
// a_same_side_range_written_backwards_still_decorates_its_lines.
static void ASameSideRangeWrittenBackwardsDecoratesItsLines() {
    Str path = StrL("file.txt");
    DiffDecoration decoration =
        DiffDecoration::New(DiffLineRange::New(path, DiffSide::Modified, 4, 2))
            .WithBackground(Rgb(255, 0, 0));
    for (size_t line = 1; line <= 5; line++) {
        DiffLinePosition position =
            DiffLinePosition::New(path, DiffSide::Modified, line);
        const DiffDecoration* found =
            DiffDecorationAt(&decoration, 1, position);
        utassert((found != nullptr) == (line >= 2 && line <= 4));
    }
    utassert(!DiffDecorationAt(
        &decoration, 1, DiffLinePosition::New(path, DiffSide::Original, 3)));
}

void TestDiff() {
    ASameSideRangeWrittenBackwardsDecoratesItsLines();
    TestParser();
    SparseHunksKeepPlatformSizedLineNumbers();
    SourceLinesComeInUnifiedOrderWithTheirPositions();
    TestTruncatedHunks();
    TestConflictsAndLanguage();
    ExcerptsKeepEachPartsLineNumbers();
    TestInlineAndRows();
    ExpandingContextKeepsTheTopSourceLine();
    ExpandingContextBelowTheTopKeepsTheScrollPosition();
    ReplacingTheVisibleDiffFileKeepsTheReleasedFileAlive();
    AllFilesCollapseAndExpandTogether();
    AnApplicationHighlighterStylesEachHunkSide();
    NextChangeWrapsOnceTheListIsScrolledToItsEnd();
    NextChangeMovesPastAChangeAlreadyOnScreen();
    WordRunsOfALargeFileAreOnTheirLines();
    AFileWithoutRowsHidesItsChangeStatistics();
    TextSizeAndFontFamilyReplaceTheThemeMonospaceFont();
    AFileNoticeCanReplaceTheDefaultMessage();
    TestDiffListFillsItsHeight();
    TheWholePatchKeepsItsHeightAfterTheFirstLayout();
    DisclosureKeepsUnchangedWrappedMeasurements();
    ModeSwitchAtTheTopKeepsTheFileHeaderInView();
    ModeSwitchPreservesTheSourceAnchorAndSelection();
    ModeSwitchKeepsTheViewportAfterASelectionReveal();
    SplitRatioSizesTheRenderedColumns();
    TheWheelScrollsPastTheRowsRenderedSoFar();
    TopVisibleLineSkipsRowsWithoutItsSide();
    AWheelScrollEmitsScrolled();
    PinnedFileFollowsTheViewportTop();
    ARevealedLineLandsBelowThePinnedHeader();
    ALineIsRevealedBelowATallAnnotationNotDrawnYet();
    ALineRevealedBeforeTheFirstFrameLandsBelowThePinnedHeader();
    ALineRevealedBeforeTheFirstFrameLandsWhereALaterRevealPutsIt();
    ARevealedLineStaysClearWhenTheLayoutChangesWithIt();
    ARevealedLineStaysClearWhenTheRowsChangeWithIt();
    AScrollRightAfterRevealingALineGoesOnFromIt();
    APlaceScrolledToAfterALineIsExact();
    CollapsingTheScrolledFileShowsItsHeader();
    TheNextFilePushesThePinnedHeaderOut();
    SplitColumnsKeepTheirGuttersWhileCodeScrolls();
    PaintedDiffLineGrowsTheHorizontalRange();
    ReplacingFilesResetsHorizontalScroll();
    AnAlwaysShownSplitScrollbarTakesAPressWithoutAHover();
    DiffWidthCandidatesUseDisplayCells();
    TheFileHeaderStaysInsideTheScrollingViewport();
    UnifiedAnnotationsStayInTheViewportWhileCodeScrolls();
    DecorationsCoverTheirRangeAndTheLastSuppliedWins();
    SpanHighlightsKeepLineAndOrderThroughTabExpansion();
    InlineChangesPaintBothSidesAndRespectExplicitSpanPriority();
    InlinePresentationLandsProgressivelyAndDropsReplacedPatches();
    BuiltInDiffSyntaxLandsFromTheExecutorAndResetsAtHunks();
    OwnedDiffHighlighterPreparesOnTheExecutorAndDisposesOnce();
    GutterMarkersActivateWithoutSelectingLines();
    DiffViewportHasALocalizedDocumentName();
    DiffLineNumberButtonsNameTheirSideAndLine();
    TextHoverReportsTheCharacterAndOnlyChanges();
    TextHitsUsePaintedSyntaxRunsAndSourceOffsets();
    AModifierAloneReportsTheCharacterAgain();
    AClaimedTextClickKeepsTheLineHandlerQuiet();
    AShortMoveAcrossACaretBoundaryStillDispatchesTheClick();
    CodeSelectionCopiesCharactersAndWords();
    DiffDoubleClickSelectsRtlAndKoreanWords();
    DiffShiftClickKeepsTheSelectedWordOrLineUnit();
    DiffDragPrefersTheClosestLineCenter();
    DiffDragAcrossFilesKeepsTheAnchorWithoutCopyingTheWrongFile();
    DiffTouchHandlesKeepBothEndpointsAcrossFiles();
    SplitCodeSelectionKeepsTheSourceSideAndTabs();
    DiffKeyboardSelectsAndExtendsSourceLines();
    DiffKeyboardScrollsBothAxesAndReachesEitherEnd();
    ExplicitDiffJumpsAlignVisibleTargets();
    DiffMeasuresWrappedLinesAndChangingAnnotations();
    NeighboringAnnotationCardsShareOneBorder();
    AFullWidthAnnotationSpansBothSplitColumns();
    AFullWidthAnnotationIsShownOnceInSplitMode();
    AHunkSeparatorOfNoneTakesNoRoom();
    AnnotationButtonPassesTheSelectedRange();
    TouchHandlesExtendAndCopyTheDiffSourceRange();
    DiffTouchHandlesFollowRightToLeftCarets();
    TouchCopyMenuKeepsLargeDiffSource();
    DiffTouchHandleScrollsAndExtendsAtTheViewportEdge();
    AnUnclaimedTextClickFallsThroughToTheLine();
    DiffPointerReportsLargeLineNumbers();
    HasLineCountsFoldedLinesButNotAbsentOnes();
}
