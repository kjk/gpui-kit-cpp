/* Not a port: Func0 and Func1 are this tree's callbacks, from SumatraPDF.

   They hand their data back unchanged, whatever it is. An OS handle is not a
   pointer and can be odd: HWNDs are under PocketNT. */

#include "Test.h"

struct FuncFixture;
static FuncFixture* gDataSeen = nullptr;
static int gArgSeen = 0;
static int gCalls = 0;

static void TakesData(FuncFixture* data) {
    gDataSeen = data;
    gCalls++;
}

static void TakesDataAndArg(FuncFixture* data, int arg) {
    gDataSeen = data;
    gArgSeen = arg;
    gCalls++;
}

static void TakesArg(int arg) {
    gArgSeen = arg;
    gCalls++;
}

static void TakesNothing() {
    gCalls++;
}

static void Reset() {
    gDataSeen = nullptr;
    gArgSeen = 0;
    gCalls = 0;
}

static void DataComesBackUnchanged(uintptr_t value) {
    auto* data = (FuncFixture*)value;

    Reset();
    MkFunc0(TakesData, data).Call();
    utassert(gCalls == 1 && gDataSeen == data);

    Reset();
    MkFunc1(TakesDataAndArg, data).Call(7);
    utassert(gCalls == 1 && gDataSeen == data && gArgSeen == 7);

    // A Func0 where a Func1 is wanted: the argument is dropped.
    Reset();
    Func1<int> dropsArg = MkFunc0(TakesData, data);
    dropsArg.Call(7);
    utassert(gCalls == 1 && gDataSeen == data);
}

static void WithoutData() {
    Reset();
    MkFunc1Void(TakesArg).Call(7);
    utassert(gCalls == 1 && gArgSeen == 7);

    Reset();
    Func1<int> dropsArg = MkFunc0Void(TakesNothing);
    dropsArg.Call(7);
    utassert(gCalls == 1);

    Func1<int> empty;
    utassert(!empty.IsValid());
    empty.Call(7);
    utassert(gCalls == 1);
}

void TestFunc() {
    TestSuite("func");
    DataComesBackUnchanged(0);
    DataComesBackUnchanged(0x1004a);
    DataComesBackUnchanged(0x1004b);
    WithoutData();
}
