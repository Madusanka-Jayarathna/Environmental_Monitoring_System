// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#pragma once

#include <cstddef>
#include <cstdint>
#include "components/libUtils/public/defines.h"

namespace FIRMWARE {

struct reading_t;
namespace STORAGE {

class Storage {
public:
    struct Option {
        Option()                = default;
        size_t _maxFileSize     = MAX_FILE_SIZE; // 1MB
        size_t _maxSpiffsSize   = MAX_SPIFFS_SIZE;// 256 KB per ring file on 1 MB SPIFFS
    };
public:
    Storage();
    ~Storage();

    // Non-copyable (owns hardware SPI & file handle)
    Storage(const Storage &) = delete;
    Storage &operator=(const Storage &) = delete;

    Option& opt() {return _opt;}
    const Option& opt() const {return _opt; }

    bool init();
    uint32_t nextSeq();
    bool appendReading(const reading_t &reading, bool countAsBuffered = false);

    bool commitAckedSeq(uint32_t seq);
    void onReplayedAcked(size_t count);
    void resetBufferedRows();
    size_t readUnackedChunk(uint32_t afterSeq, reading_t *outBuffer, size_t maxCount);

    uint32_t lastPersistedSeq() const { return _persistedSeq; }
    uint32_t lastAckedSeq() const { return _ackedSeq; }
    uint32_t unackedCount() const {
        return (_persistedSeq > _ackedSeq) ? (_persistedSeq - _ackedSeq) : 0;
    }
    uint32_t bufferedCount() const { return _bufferedRows; }
    bool isMounted() const { return _isMounted; }
    bool isUsingFallback() const { return !_isMounted && _spiffsMounted; }

private:
    bool initNvs();
    void recoverMaxSeqFromStorage();
    uint32_t countRowsAfterSeq(const char *path, uint32_t afterSeq);
    void recoverBufferedCount();
    bool persistU32ToNvs(const char *key, uint32_t value);
    bool mountSpiffs();
    bool mountSdCard();
    bool openActiveFile();

    void unmountSdCard();
    void switchToFallback(const char *reason);
    void rotateIfNeeded();

    struct StreamCursor {
        bool     valid    = false;
        size_t   fileIdx  = 0;
        long     offset   = 0;
        uint32_t afterSeq = 0;
    };

    const char *activePath() const;

    size_t currentMaxFileSize() const;
    uint32_t readMaxSeqFromTail(const char *path);
    void resetReplayCursor();
    size_t readFileAfterSeq(
        const char *path,
        size_t fileIdx,
        uint32_t afterSeq,
        long startOffset,
        long *endOffset,
        reading_t *outBuffer,
        size_t *outFileIdx,
        long *outStartOffsets,
        size_t maxCount
    );
    size_t readStreamChunk(
        const char *const *filesOldestFirst,
        size_t fileCount,
        StreamCursor &cursor,
        uint32_t afterSeq,
        reading_t *outBuffer,
        size_t *outFileIdx,
        long *outStartOffsets,
        size_t maxCount,
        size_t &nextFileIdx,
        long &nextOffset
    );

private:
    Option          _opt;
    void             *_mutex              = nullptr;
    uint32_t          _nvsHandle          = 0;
    uint32_t          _nextSeq            = 0;
    uint32_t          _persistedSeq       = 0;
    uint32_t          _ackedSeq           = 0;
    uint32_t          _bufferedRows       = 0;
    uint32_t          _lastNvsSeqValue    = 0;
    uint32_t          _lastNvsAckValue    = 0;
    int64_t           _lastNvsSeqPersistUs= 0;
    int64_t           _lastNvsAckPersistUs= 0;
    int64_t           _lastPersistWriteUs = 0;
    int64_t           _lastSdRetryUs      = 0;
    StreamCursor      _spiffsCursor{};
    StreamCursor      _sdCursor{};
    bool              _mergeActive        = false;
    uint32_t          _mergeAfterSeq      = 0;
    bool              _isMounted          = false;
    bool              _spiffsMounted      = false;
    bool              _spiBusReady        = false;
    void             *_activeFile         = nullptr;
    void             *_card               = nullptr;
};

} // namespace STORAGE
} // namespace FIRMWARE
