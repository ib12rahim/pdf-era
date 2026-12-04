// PDF ERA - background tile / preview rendering.
#pragma once

#include "PdfDocument.h"

#include <QObject>
#include <QThreadPool>
#include <QImage>
#include <atomic>
#include <memory>

namespace era {

struct RenderRequest {
    int viewId = 0;
    DocPtr doc;
    int page = 0;
    double scale = 1.0;     // device pixels per point
    int rotation = 0;
    QRect area;             // device pixel rect inside the page image
    quint64 key = 0;        // opaque key echoed back to the view
    int revision = 0;
    std::shared_ptr<std::atomic<quint64>> generation; // current generation of the view
    quint64 gen = 0;        // generation when requested (0 = never cancel)
    int priority = 0;
};

class RenderService : public QObject {
    Q_OBJECT
public:
    static RenderService *instance();
    void request(const RenderRequest &req);
    int newViewId() { return ++m_nextViewId; }
    void waitForIdle();

signals:
    // Emitted in the GUI thread. image is null when the job was dropped or failed.
    void rendered(int viewId, quint64 key, int revision, const QImage &image);

private:
    RenderService();
    QThreadPool m_pool;
    std::atomic<int> m_nextViewId{0};
};

} // namespace era
