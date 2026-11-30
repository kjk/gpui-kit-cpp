/* gpui's ownership_post example, ported: zed-industries/zed,
   crates/gpui/examples/ownership_post.rs.

   Rust subscribes one entity to another, then mutates the emitter and expects
   the subscriber to have already seen the event -- `Entity::update` runs
   observers and subscriptions before it returns, so the state read after it is
   the post-event one. The C++ port keeps the same contract: Emit dispatches
   synchronously, and the check below fails the run if it did not.

   Headless: no window is opened; this is about entity ownership, not paint. */

#include "gpui.h"

using namespace gpui;

struct CounterChange {
    int increment = 0;
};

struct Counter {
    int count = 0;

    static void OnChange(Counter* self, Ctx*, const CounterChange* ev) {
        self->count += ev->increment * 2;
    }
};

namespace gpui {

// impl EventEmitter<Change> for Counter {}
template <>
struct EventEmitter<Counter, CounterChange> {};

} // namespace gpui

int GpuiMain(int argc, char** argv) {
    (void)argc;
    (void)argv;
    App* app = AppNew();

    Entity<Counter> counter = EntityNewState<Counter>(app);
    counter.Get(app)->count = 0;

    Entity<Counter> subscriber = EntityNewState<Counter>(app);
    Subscription sub = SubscribeTo(app, counter, subscriber,
                                  &Counter::OnChange);
    (void)sub; // .detach() in Rust: nothing unsubscribes.
    subscriber.Get(app)->count = counter.Get(app)->count * 2;

    // counter.update(|c, cx| { c.count += 2; cx.notify(); cx.emit(..) })
    counter.Get(app)->count += 2;
    {
        Ctx cx = {};
        cx.app = app;
        CounterChange ev{2};
        Emit(&cx, counter, &ev);
    }

    int seen = subscriber.Get(app)->count;
    int want = 4;
    AppFree(app);
    if (seen != want) {
        logf("ownership_post: subscriber saw %d, expected %d", seen, want);
        return 1;
    }
    logf("ownership_post: ok (%d)", seen);
    return 0;
}
