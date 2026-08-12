// Copyright (c) 2019 The PIVX developers
// Copyright (c) 2021-2022 The DECENOMY Core Developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "qt/pivx/splash.h"
#include "qt/pivx/forms/ui_splash.h"
#include "QFile"

#include "init.h"
#include "guiinterface.h"
#include "networkstyle.h"
#include "util.h"
#include "version.h"
#include "guiutil.h"

#ifdef ENABLE_WALLET
#include "wallet/wallet.h"
#endif

#include <QCloseEvent>
#include <QScreen>
#include <QIcon>
#include <QPixmap>
#include <QApplication>
#include <QPainter>
#include <QPaintEvent>

#include <iostream>

using namespace boost::placeholders;

Splash::Splash(Qt::WindowFlags f, const NetworkStyle* networkStyle) :
    QWidget(nullptr, f | Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
    ui(new Ui::Splash)
{
    ui->setupUi(this);
    QString titleText = tr("Flits");
    QString titleAddText = networkStyle->getTitleAddText();
    setWindowTitle(titleText + " " + titleAddText);

    // Qt 5.15 + Windows 11 DWM: WA_TranslucentBackground makes the whole splash
    // invisible when stylesheet-driven content fails to composite. Use an opaque
    // window with an explicit pixmap background instead.
    setAttribute(Qt::WA_TranslucentBackground, false);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAttribute(Qt::WA_NoSystemBackground, false);
    setAutoFillBackground(true);

    // Fixed geometry from the .ui form
    const QSize splashSize(768, 431);
    resize(splashSize);
    setFixedSize(splashSize);

    // Load splash background into member pixmap for paintEvent
    m_bg = QPixmap(":/bg-splash-png");
    if (m_bg.isNull())
        m_bg = QPixmap(":/images/splash");
    if (!m_bg.isNull() && m_bg.size() != splashSize)
        m_bg = m_bg.scaled(splashSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    // Solid fallback palette so the window is never fully transparent
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(0x12, 0x1b, 0x35));
    setPalette(pal);

    // Optional thin stylesheet for progress bar colors only (no translucent bg)
    setStyleSheet(
        "QWidget#Splash { background-color: #121b35; }"
        "QProgressBar { border: 0; background: #1a2744; }"
        "QProgressBar::chunk { background: #3268fc; }"
        "QLabel { color: #ffffff; background: transparent; }"
        "QPushButton { background: transparent; border: 0; }"
    );

    ui->progressBar->setTextVisible(false);
    ui->progressBar->setMaximum(0); // busy indicator
    ui->progressBar->setMinimum(0);
    ui->progressBar->setAttribute(Qt::WA_TranslucentBackground, false);

    // Logo via setIcon (QPushButton in the .ui)
    {
        QPixmap logo(":/img-logo-pivx-png");
        if (!logo.isNull()) {
            ui->imgLogo->setIcon(QIcon(logo));
            ui->imgLogo->setIconSize(QSize(395, 348));
            ui->imgLogo->setFlat(true);
            ui->imgLogo->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            ui->imgLogo->setStyleSheet("background: transparent; border: 0;");
        }
    }

    // Always show full four-digit version (e.g. 3.1.0.0); FormatVersionFriendly drops BUILD when 0.
    ui->lblVersion->setText(QString(tr("VERSION %1.%2.%3.%4"))
                                .arg(CLIENT_VERSION_MAJOR)
                                .arg(CLIENT_VERSION_MINOR)
                                .arg(CLIENT_VERSION_REVISION)
                                .arg(CLIENT_VERSION_BUILD));
    ui->lblMessage->setText(tr("Loading..."));

    // Center on primary screen
    if (QScreen* screen = QGuiApplication::primaryScreen())
        move(screen->geometry().center() - QRect(QPoint(), splashSize).center());

    subscribeToCoreSignals();
}

Splash::~Splash()
{
    unsubscribeFromCoreSignals();
    delete ui;
}

void Splash::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (!m_bg.isNull()) {
        p.drawPixmap(rect(), m_bg);
    } else {
        p.fillRect(rect(), QColor(0x12, 0x1b, 0x35));
    }
}

void Splash::slotFinish(QWidget* mainWin)
{
    Q_UNUSED(mainWin);
    // Normal completion after AppInit2: hide and destroy WITHOUT calling close().
    // close() would fire closeEvent() -> StartShutdown() and kill the wallet
    // immediately after a successful start (seen in debug.log as PrepareShutdown
    // right after "Done loading").
    hide();
    deleteLater();
}

static void InitMessage(Splash* splash, const std::string& message)
{
    QMetaObject::invokeMethod(splash, "showMessage",
                              Qt::QueuedConnection,
                              Q_ARG(QString, QString::fromStdString(message)),
                              Q_ARG(int, Qt::AlignBottom | Qt::AlignHCenter),
                              Q_ARG(QColor, QColor(100, 100, 100)));
}

static void ShowProgress(Splash* splash, const std::string& title, int nProgress)
{
    InitMessage(splash, title + strprintf("%d", nProgress) + "%");
}

#ifdef ENABLE_WALLET
static void ConnectWallet(Splash* splash, CWallet* wallet)
{
    wallet->ShowProgress.connect(boost::bind(ShowProgress, splash, _1, _2));
}
#endif

void Splash::subscribeToCoreSignals()
{
    uiInterface.InitMessage.connect(boost::bind(InitMessage, this, _1));
    uiInterface.ShowProgress.connect(boost::bind(ShowProgress, this, _1, _2));
#ifdef ENABLE_WALLET
    uiInterface.LoadWallet.connect(boost::bind(ConnectWallet, this, _1));
#endif
}

void Splash::unsubscribeFromCoreSignals()
{
    // TODO: Fix boost signals2 disconnect issue with bind
}

void Splash::showMessage(const QString& message, int alignment, const QColor& color)
{
    Q_UNUSED(alignment);
    Q_UNUSED(color);
    ui->lblMessage->setText(message);
    // Keep splash painting while init messages stream in from the core thread
    repaint();
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

void Splash::closeEvent(QCloseEvent* event)
{
    StartShutdown(); // allows an "emergency" shutdown during startup
    event->ignore();
}
