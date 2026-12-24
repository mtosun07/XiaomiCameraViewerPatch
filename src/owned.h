/* A menu or a dialog that belongs to a window of the app. The app can delete that window while it is open, for example
 * when the user is logged out, and this one goes with it. So it is never on the stack, and whoever has waited for it
 * looks afterwards whether it is still there. */
#ifndef OWNED_H
#define OWNED_H
#include <QPointer>

template <class W> class Owned {
public:
    explicit Owned(W *w) : m_w(w) {}
    ~Owned() { delete m_w.data(); }
    Owned(const Owned &) = delete;
    Owned &operator=(const Owned &) = delete;
    W *operator->() const { return m_w.data(); }
    W *get() const { return m_w.data(); }
    explicit operator bool() const { return !m_w.isNull(); }

private:
    QPointer<W> m_w;
};
#endif
