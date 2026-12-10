#include "shell/storage.h"

#include <errno.h>
#include <stdio.h>

namespace gpui::shell {

static void StorageError(Str* error, Str message) {
    if (!error) return;
    StrFree(*error);
    *error = StrDup(message);
}

static void ClearError(Str* error) {
    if (!error) return;
    StrFree(*error);
    *error = {};
}

void StorageWrite::Free() {
    StrFree(path);
    StrFree(body);
    *this = {};
}

Storage::Storage(bool writes) : persisted(writes) {}

Storage::~Storage() {
    ResetEntries();
    for (int i = 0; i < len(waiters); i++) delete waiters[i];
    VecReset(waiters);
    StrFree(path);
}

void Storage::ResetEntries() {
    for (int i = 0; i < len(entries); i++) {
        StrFree(entries[i]->key);
        StrFree(entries[i]->value);
        delete entries[i];
    }
    VecReset(entries);
    VecReset(buckets);
    encodedBytes = 2;
}

bool Storage::SetPath(Str value, Str* error) {
    ClearError(error);
    if (inFlight || len(waiters)) {
        StorageError(error, StrL("cannot replace the localStorage path while a "
                                 "write or flush is pending"));
        return false;
    }
    ResetEntries();
    StrFree(path);
    path = StrDup(value);
    revision = 0;
    written = 0;
    inFlight = 0;
    failed = 0;
    if (!path.s && len(value) != 0) {
        StorageError(error, StrL("allocating the storage path failed"));
        return false;
    }
    return Load(error);
}

bool Storage::Load(Str* error) {
    if (!persisted || !path) return true;
    FILE* file = PlatFileOpen(path, "rb");
    if (!file) {
        if (errno == ENOENT) return true;
        StorageError(error, fmt("cannot read storage file `%s`", path));
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        StorageError(error, fmt("cannot read storage file `%s`", path));
        return false;
    }
    long size = ftell(file);
    if (size < 0 || size > kMaxStorageBytes || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        StorageError(error,
                     fmt("storage file `%s` exceeds the 8 MiB limit", path));
        return false;
    }
    char* bytes = (char*)Alloc(nullptr, (int)size + 1);
    if (!bytes) {
        fclose(file);
        StorageError(error, StrL("allocating the storage file failed"));
        return false;
    }
    size_t got = fread(bytes, 1, (size_t)size, file);
    fclose(file);
    bytes[size] = 0;
    if (got != (size_t)size) {
        Free(nullptr, bytes);
        StorageError(error, fmt("cannot read storage file `%s`", path));
        return false;
    }
    Arena* arena = ArenaNew();
    JsonValue* root = JsonParse(arena, Str(bytes, (int)size));
    bool ok = root && root->kind == JsonKind::Object;
    for (JsonValue* item = ok ? root->first : nullptr; item;
         item = item->next) {
        if (item->kind != JsonKind::String || len(entries) >= kMaxStorageKeys ||
            len(item->key) > kMaxStorageValueBytes ||
            len(item->str) > kMaxStorageValueBytes) {
            ok = false;
            break;
        }
        uint64_t hash =
            Fnv1a64(kFnv1aBasis64, item->key.s, (size_t)len(item->key));
        int valueBytes = (int)JsonStringEncodedSize(item->str);
        if (!Insert(item->key, hash, item->str, valueBytes, error)) {
            ok = false;
            break;
        }
    }
    ArenaDelete(arena);
    Free(nullptr, bytes);
    if (!ok) {
        ResetEntries();
        if (!error || !*error) {
            StorageError(error,
                         fmt("`%s` is not a valid shell storage file", path));
        }
    }
    return ok;
}

static int StorageBucket(uint64_t hash, int count) {
    return (int)(hash & (uint64_t)(count - 1));
}

StorageEntry* Storage::Find(Str key, uint64_t hash) const {
    if (!len(buckets)) return nullptr;
    for (StorageEntry* entry = buckets[StorageBucket(hash, len(buckets))];
         entry; entry = entry->nextInBucket) {
        if (entry->hash == hash && StrEq(entry->key, key)) return entry;
    }
    return nullptr;
}

Str Storage::Get(Str key) const {
    StorageEntry* entry =
        Find(key, Fnv1a64(kFnv1aBasis64, key.s, (size_t)len(key)));
    return entry ? entry->value : Str{};
}

bool Storage::GrowBuckets() {
    int capacity = len(buckets) ? len(buckets) * 2 : 8;
    if (!VecResize(buckets, capacity)) return false;
    memset(buckets.els, 0, (size_t)capacity * sizeof(StorageEntry*));
    for (int i = len(entries) - 1; i >= 0; i--) {
        StorageEntry* entry = entries[i];
        StorageEntry*& first = buckets[StorageBucket(entry->hash, capacity)];
        entry->nextInBucket = first;
        first = entry;
    }
    return true;
}

bool Storage::Encode(Str* encoded, Str* error) const {
    StrFree(*encoded);
    *encoded = {};
    StrBuilder body;
    if (!body.Reserve(encodedBytes)) {
        StorageError(error, StrL("allocating the encoded storage file failed"));
        return false;
    }
    JsonWriter writer;
    writer.out = &body;
    writer.BeginObject();
    for (int i = 0; i < len(entries); i++) {
        writer.String(entries[i]->key, entries[i]->value);
    }
    writer.EndObject();
    if (len(body) != encodedBytes) {
        StorageError(error, StrL("encoding the storage file failed"));
        return false;
    }
    *encoded = body.TakeStr();
    return true;
}

static bool StorageFitsEncodedSize(int bytes, Str* error) {
    if (bytes <= kMaxStorageBytes) return true;
    StorageError(error,
                 StrL("the encoded storage file exceeds the 8 MiB limit"));
    return false;
}

bool Storage::Insert(Str key, uint64_t hash, Str value, int valueBytes,
                     Str* error) {
    if (len(entries) >= kMaxStorageKeys) {
        StorageError(error, StrL("storage reached its 4096-key limit"));
        return false;
    }
    int keyBytes = (int)JsonStringEncodedSize(key);
    int total = encodedBytes + keyBytes + 1 + valueBytes + (len(entries) > 0);
    if (!StorageFitsEncodedSize(total, error)) return false;
    if (len(entries) == len(buckets) && !GrowBuckets()) {
        StorageError(error, StrL("allocating the storage index failed"));
        return false;
    }

    StorageEntry* entry = new StorageEntry();
    entry->key = StrDup(key.s ? key : StrL(""));
    entry->value = StrDup(value);
    entry->hash = hash;
    entry->keyBytes = keyBytes;
    entry->valueBytes = valueBytes;
    if (!entry->key.s || (!entry->value.s && len(value)) ||
        !VecAppend(entries, entry)) {
        StrFree(entry->key);
        StrFree(entry->value);
        delete entry;
        StorageError(error, StrL("allocating the storage entry failed"));
        return false;
    }
    // Keep an older disk file with duplicate keys readable in insertion order.
    StorageEntry** link = &buckets[StorageBucket(hash, len(buckets))];
    while (*link) link = &(*link)->nextInBucket;
    *link = entry;
    encodedBytes = total;
    return true;
}

void Storage::Touch() {
    revision++;
    if (revision == 0) revision = 1;
}

bool Storage::Set(Str key, Str value, Str* error) {
    ClearError(error);
    if (len(key) > kMaxStorageValueBytes ||
        len(value) > kMaxStorageValueBytes) {
        StorageError(error,
                     StrL("a storage key or value exceeds the 1 MiB limit"));
        return false;
    }
    int valueBytes = (int)JsonStringEncodedSize(value);
    uint64_t hash = Fnv1a64(kFnv1aBasis64, key.s, (size_t)len(key));
    if (StorageEntry* entry = Find(key, hash)) {
        int total = encodedBytes - entry->valueBytes + valueBytes;
        if (!StorageFitsEncodedSize(total, error)) return false;
        Str copy = StrDup(value);
        if (!copy.s && len(value)) {
            StorageError(error, StrL("allocating the storage value failed"));
            return false;
        }
        StrFree(entry->value);
        entry->value = copy;
        entry->valueBytes = valueBytes;
        encodedBytes = total;
        Touch();
        return true;
    }
    if (!Insert(key, hash, value, valueBytes, error)) return false;
    Touch();
    return true;
}

bool Storage::Remove(Str key, Str* error) {
    ClearError(error);
    for (int i = 0; i < len(entries); i++) {
        if (!StrEq(entries[i]->key, key)) continue;
        StorageEntry* entry = entries[i];
        encodedBytes -=
            entry->keyBytes + 1 + entry->valueBytes + (len(entries) > 1);
        StorageEntry** link =
            &buckets[StorageBucket(entry->hash, len(buckets))];
        while (*link != entry) link = &(*link)->nextInBucket;
        *link = entry->nextInBucket;
        for (int j = i + 1; j < len(entries); j++) entries[j - 1] = entries[j];
        entries.len--;
        StrFree(entry->key);
        StrFree(entry->value);
        delete entry;
        // Only a removal that changed something is a revision: removing a
        // key that was not there leaves nothing to write.
        Touch();
        break;
    }
    return true;
}

bool Storage::Clear(Str* error) {
    ClearError(error);
    if (len(entries)) {
        ResetEntries();
        Touch();
    }
    return true;
}

Str Storage::Key(int index) const {
    return index >= 0 && index < len(entries) ? entries[index]->key : Str{};
}

bool Storage::IsDirty() const {
    return persisted && revision > written;
}

bool Storage::BeginWrite(StorageWrite* write, Str* error) {
    ClearError(error);
    if (!write) {
        StorageError(error, StrL("a storage write needs an output record"));
        return false;
    }
    write->Free();
    if (inFlight || !IsDirty() || failed == revision) return true;
    if (!path) {
        StorageError(error, StrL("localStorage has no backing file; call "
                                 "ShellSetStoragePath first"));
        return false;
    }
    uint64_t snapshotRevision = revision;
    StorageWrite pending;
    pending.revision = snapshotRevision;
    pending.path = StrDup(path);
    if ((!pending.path.s && len(path) != 0) || !Encode(&pending.body, error)) {
        pending.Free();
        write->revision = snapshotRevision;
        return false;
    }
    inFlight = snapshotRevision;
    *write = pending;
    pending = {};
    pending.Free();
    return true;
}

void Storage::ReadyThrough(uint64_t through, Vec<StorageWaiter*>* ready) {
    int keep = 0;
    for (int i = 0; i < len(waiters); i++) {
        StorageWaiter* waiter = waiters[i];
        if (waiter->revision <= through && ready && VecAppend(*ready, waiter)) {
            continue;
        } else if (waiter->revision <= through && !ready) {
            delete waiter;
            continue;
        } else {
            waiters[keep++] = waiter;
        }
    }
    waiters.len = keep;
}

void Storage::FinishWrite(uint64_t writeRevision, bool ok,
                          Vec<StorageWaiter*>* ready) {
    if (inFlight == writeRevision) inFlight = 0;
    if (ok) {
        if (written < writeRevision) written = writeRevision;
        if (failed && failed <= writeRevision) failed = 0;
    } else {
        failed = writeRevision;
    }
    ReadyThrough(writeRevision, ready);
}

void Storage::AbortWrite(uint64_t writeRevision, Vec<StorageWaiter*>* ready) {
    // A write that could not start is a write that failed: the in-flight
    // mark comes off and the waiters up to it are settled, as failed, instead
    // of waiting for a completion that will never come.
    FinishWrite(writeRevision, false, ready);
}

bool Storage::Wait(Func1<StorageOutcome> settle, StorageWaiter** waiter,
                   bool* immediate, Str* error) {
    ClearError(error);
    if (waiter) *waiter = nullptr;
    if (immediate) *immediate = false;
    if (!IsDirty() && !inFlight) {
        if (immediate) *immediate = true;
        return true;
    }
    if (len(waiters) >= kMaxStorageWaiters) {
        StorageError(
            error,
            StrL(
                "localStorage.flush() exceeded the 1024 pending-waiter limit"));
        return false;
    }
    if (!inFlight && failed == revision) failed = 0;
    StorageWaiter* pending = new StorageWaiter();
    pending->revision = revision;
    pending->settle = settle;
    if (!VecAppend(waiters, pending)) {
        delete pending;
        StorageError(error,
                     StrL("allocating a localStorage flush waiter failed"));
        return false;
    }
    if (waiter) *waiter = pending;
    return true;
}

void Storage::CancelWaiter(StorageWaiter* waiter) {
    if (!waiter) return;
    for (int i = 0; i < len(waiters); i++) {
        if (waiters[i] != waiter) continue;
        for (int j = i + 1; j < len(waiters); j++) waiters[j - 1] = waiters[j];
        waiters.len--;
        delete waiter;
        return;
    }
}

bool StoragePersist(const StorageWrite& write, Str* error) {
    ClearError(error);
    if (!write.path) {
        StorageError(error, StrL("localStorage write has no path"));
        return false;
    }
    Str temporary = StrDup(fmt("%s.tmp", write.path));
    FILE* file = temporary.s ? PlatFileOpen(temporary, "wb") : nullptr;
    bool ok = file && fwrite(write.body.s, 1, (size_t)len(write.body), file) ==
                          (size_t)len(write.body);
    if (file && fclose(file) != 0) ok = false;
    if (ok) ok = StorageReplaceFile(temporary, write.path, error);
    if (!ok) {
        if (temporary.s) PlatFileRemove(temporary);
        if (!error || !*error) {
            StorageError(error,
                         fmt("cannot write storage file `%s`", write.path));
        }
    }
    StrFree(temporary);
    return ok;
}

} // namespace gpui::shell
