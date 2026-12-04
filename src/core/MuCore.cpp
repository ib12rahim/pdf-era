#include "MuCore.h"

#include <mutex>
#include <array>
#include <QDebug>

namespace era {

static fz_context *g_base = nullptr;
static std::array<std::mutex, FZ_LOCK_MAX> g_locks;

static void lockFn(void *, int lock) { g_locks[lock].lock(); }
static void unlockFn(void *, int lock) { g_locks[lock].unlock(); }

static void warnFn(void *, const char *msg)
{
    // MuPDF warnings are frequent on CAD exports; keep them out of release output.
#ifndef NDEBUG
    qDebug() << "mupdf warning:" << msg;
#else
    Q_UNUSED(msg);
#endif
}

static void errorFn(void *, const char *msg)
{
#ifndef NDEBUG
    qDebug() << "mupdf error:" << msg;
#else
    Q_UNUSED(msg);
#endif
}

void initMuPdf()
{
    if (g_base)
        return;
    static fz_locks_context locks = { nullptr, lockFn, unlockFn };
    // 512 MB store: glyph cache, decoded images and fonts shared by all threads.
    g_base = fz_new_context(nullptr, &locks, size_t(512) << 20);
    if (!g_base)
        throw MuError(QStringLiteral("Cannot create MuPDF context"));
    fz_set_warning_callback(g_base, warnFn, nullptr);
    fz_set_error_callback(g_base, errorFn, nullptr);
    fz_try(g_base)
        fz_register_document_handlers(g_base);
    fz_catch(g_base)
    {
        fz_drop_context(g_base);
        g_base = nullptr;
        throw MuError(QStringLiteral("Cannot register document handlers"));
    }
    // Anti-aliasing tuned for thin CAD lines.
    fz_set_aa_level(g_base, 8);
    fz_set_graphics_min_line_width(g_base, 0.0f);
}

void shutdownMuPdf()
{
    if (g_base) {
        fz_drop_context(g_base);
        g_base = nullptr;
    }
}

fz_context *baseContext() { return g_base; }

ThreadContext::ThreadContext()
{
    m_ctx = fz_clone_context(g_base);
    if (!m_ctx)
        throw MuError(QStringLiteral("Cannot clone MuPDF context"));
}

ThreadContext::~ThreadContext()
{
    if (m_ctx)
        fz_drop_context(m_ctx);
}

fz_context *tctx()
{
    thread_local ThreadContext t;
    return t.get();
}

QString lastError(fz_context *ctx)
{
    return qs(fz_caught_message(ctx));
}

} // namespace era
