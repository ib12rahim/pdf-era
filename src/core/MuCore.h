// PDF ERA - MuPDF context management.
// One base fz_context with real locks; every thread works on a clone.
#pragma once

extern "C" {
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
}

#include <QString>
#include <QByteArray>
#include <stdexcept>

namespace era {

// Base context shared by the process (created once in main()).
fz_context *baseContext();
void initMuPdf();
void shutdownMuPdf();

// RAII: a cloned context for the current thread / job.
class ThreadContext {
public:
    ThreadContext();
    ~ThreadContext();
    ThreadContext(const ThreadContext &) = delete;
    ThreadContext &operator=(const ThreadContext &) = delete;
    fz_context *get() const { return m_ctx; }
    operator fz_context *() const { return m_ctx; }
private:
    fz_context *m_ctx = nullptr;
};

// Cloned context owned by the calling thread (created on first use).
fz_context *tctx();

// Exception carrying a MuPDF error message.
class MuError : public std::runtime_error {
public:
    explicit MuError(const QString &msg) : std::runtime_error(msg.toStdString()) {}
};

// Convert UTF-8 C string from MuPDF to QString.
inline QString qs(const char *s) { return s ? QString::fromUtf8(s) : QString(); }

// Path suitable for fz_open_document (UTF-8; MuPDF handles UTF-8 paths on Windows).
inline QByteArray fzPath(const QString &p) { return p.toUtf8(); }

// Last caught MuPDF error message for this context.
QString lastError(fz_context *ctx);

} // namespace era

// Helper macro: run MuPDF code, convert fz errors into era::MuError.
#define ERA_MU_TRY(ctx, code)                                   \
    do {                                                        \
        QString era_err__;                                      \
        bool era_failed__ = false;                              \
        fz_try(ctx) { code; }                                   \
        fz_catch(ctx) {                                         \
            era_failed__ = true;                                \
            era_err__ = era::lastError(ctx);                    \
        }                                                       \
        if (era_failed__) throw era::MuError(era_err__);        \
    } while (0)
