#include "RenderService.h"

#include <QRunnable>
#include <QMetaObject>
#include <QThread>

namespace era {

RenderService *RenderService::instance()
{
    static RenderService *s = new RenderService;
    return s;
}

RenderService::RenderService()
{
    const int cores = QThread::idealThreadCount();
    m_pool.setMaxThreadCount(qBound(2, cores - 1, 12));
    m_pool.setExpiryTimeout(-1);
}

void RenderService::waitForIdle()
{
    m_pool.waitForDone();
}

void RenderService::request(const RenderRequest &req)
{
    RenderService *self = this;
    m_pool.start([req, self]() {
        QImage img;
        const bool stale = req.gen != 0 && req.generation && req.generation->load() != req.gen;
        if (!stale && req.doc) {
            fz_context *ctx = tctx();
            DisplayListPtr dl = req.doc->displayList(ctx, req.page);
            const bool staleNow = req.gen != 0 && req.generation && req.generation->load() != req.gen;
            if (dl && !staleNow)
                img = PdfDocument::renderArea(ctx, dl.get(), req.doc->pageBounds(req.page), req.scale,
                                              req.rotation, req.area);
        }
        const int viewId = req.viewId;
        const quint64 key = req.key;
        const int rev = req.revision;
        QMetaObject::invokeMethod(self, [self, viewId, key, rev, img]() {
            emit self->rendered(viewId, key, rev, img);
        }, Qt::QueuedConnection);
    }, req.priority);
}

} // namespace era
