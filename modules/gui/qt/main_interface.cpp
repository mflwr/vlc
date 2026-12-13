/*****************************************************************************
 * main_interface.cpp : Main interface
 ****************************************************************************
 * Copyright (C) 2006-2011 VideoLAN and AUTHORS
 * $Id$
 *
 * Authors: Clément Stenac <zorglub@videolan.org>
 *          Jean-Baptiste Kempf <jb@videolan.org>
 *          Ilkka Ollakka <ileoo@videolan.org>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "qt.hpp"

#include "main_interface.hpp"
#include "input_manager.hpp"                    // Creation
#include "actions_manager.hpp"                  // killInstance

#include "util/customwidgets.hpp"               // qtEventToVLCKey, QVLCStackedWidget
#include "util/qt_dirs.hpp"                     // toNativeSeparators
#include "util/imagehelper.hpp"

#include "components/interface_widgets.hpp"     // bgWidget, videoWidget
#include "components/controller.hpp"            // controllers
#include "components/playlist/playlist.hpp"     // plWidget
#include "dialogs/firstrun.hpp"                 // First Run
#include "dialogs/playlist.hpp"                 // PlaylistDialog

#include "menus.hpp"                            // Menu creation
#include "recents.hpp"                          // RecentItems when DnD

#include <QCloseEvent>
#include <QKeyEvent>

#include <QUrl>
#include <QSize>
#include <QDate>
#include <QMimeData>

#include <QWindow>
#include <QMenu>
#include <QMenuBar>
#include <QLabel>
#include <QStackedWidget>
#include <QScreen>
#include <QFileDialog>
#include <QCheckBox>
#include <QMessageBox>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QPushButton>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTabBar>
#include <QToolButton>

#ifndef QT_NO_STATUSBAR
# include <QStatusBar>
#endif

#if ! HAS_QT510 && defined(QT_HAS_X11)
# include <QX11Info>
# include <X11/Xlib.h>
#endif

#include <QTimer>

#include <vlc_interface.h>                    /* EXTENSIONS_VIDEO_CSV */
#include <vlc_actions.h>                    /* Wheel event */
#include <vlc_vout_display.h>               /* vout_thread_t and VOUT_ events */

// #define DEBUG_INTF

/* Callback prototypes */
static int PopupMenuCB( vlc_object_t *p_this, const char *psz_variable,
                        vlc_value_t old_val, vlc_value_t new_val, void *param );
static int IntfShowCB( vlc_object_t *p_this, const char *psz_variable,
                       vlc_value_t old_val, vlc_value_t new_val, void *param );
static int IntfBossCB( vlc_object_t *p_this, const char *psz_variable,
                       vlc_value_t old_val, vlc_value_t new_val, void *param );
static int IntfRaiseMainCB( vlc_object_t *p_this, const char *psz_variable,
                           vlc_value_t old_val, vlc_value_t new_val,
                           void *param );
static int VideoTabKeyCB( vlc_object_t *, const char *, vlc_value_t,
                          vlc_value_t value, void *param )
{
    const int key = value.i_int;
    if( key == ( KEY_MODIFIER_CTRL | KEY_TAB ) ||
        key == ( KEY_MODIFIER_CTRL | KEY_MODIFIER_SHIFT | KEY_TAB ) )
    {
        // A native video window reports its keys from a video-output thread.
        auto *window = static_cast<MainInterface *>( param );
        QMetaObject::invokeMethod( window, "cycleVideoTabs", Qt::QueuedConnection,
                                   Q_ARG( int, (key & KEY_MODIFIER_SHIFT) ? -1 : 1 ) );
    }
    return VLC_SUCCESS;
}

const QEvent::Type MainInterface::ToolbarsNeedRebuild =
        (QEvent::Type)QEvent::registerEventType();

MainInterface::MainInterface( intf_thread_t *_p_intf ) : QVLCMW( _p_intf )
{
    /* Variables initialisation */
    bgWidget             = NULL;
    videoWidget          = NULL;
    playlistWidget       = NULL;
    stackCentralOldWidget= NULL;
    lastWinScreen        = NULL;
    sysTray              = NULL;
    fullscreenControls   = NULL;
    cryptedLabel         = NULL;
    controls             = NULL;
    inputC               = NULL;

    b_hideAfterCreation  = false; // --qt-start-minimized
    playlistVisible      = false;
    input_name           = "";
    b_interfaceFullScreen= false;
    b_hasPausedWhenMinimized = false;
    i_kc_offset          = false;
    b_maximizedView      = false;
    b_isWindowTiled      = false;

    /* Ask for Privacy */
    FirstRun::CheckAndRun( this, p_intf );

    /**
     *  Configuration and settings
     *  Pre-building of interface
     **/
    /* Main settings */
    setFocusPolicy( Qt::StrongFocus );
    setAcceptDrops( true );
    setWindowRole( "vlc-main" );
    setWindowIcon( QApplication::windowIcon() );
    setWindowOpacity( var_InheritFloat( p_intf, "qt-opacity" ) );

    /* Does the interface resize to video size or the opposite */
    b_autoresize = var_InheritBool( p_intf, "qt-video-autoresize" );

    /* Are we in the enhanced always-video mode or not ? */
    b_minimalView = var_InheritBool( p_intf, "qt-minimal-view" );

    /* Do we want anoying popups or not */
    i_notificationSetting = var_InheritInteger( p_intf, "qt-notification" );

    /* */
    b_pauseOnMinimize = var_InheritBool( p_intf, "qt-pause-minimized" );

    /* Set the other interface settings */
    settings = getSettings();

    /* */
    b_plDocked = getSettings()->value( "MainWindow/pl-dock-status", true ).toBool();

    /* Should the UI stays on top of other windows */
    b_interfaceOnTop = var_InheritBool( p_intf, "video-on-top" );

    /**************************
     *  UI and Widgets design
     **************************/
    setVLCWindowsTitle();

    /************
     * Menu Bar *
     ************/
    VLCMenuBar::createMenuBar( this, p_intf );
    connect( THEMIM->getIM(), &InputManager::voutListChanged,
             THEDP, &DialogsProvider::destroyPopupMenu );

    createMainWidget( settings );

#ifndef QT_NO_STATUSBAR
    /**************
     * Status Bar *
     **************/
    createStatusBar();
    setStatusBarVisibility( getSettings()->value( "MainWindow/status-bar-visible", false ).toBool() );
#endif

    /*********************************
     * Create the Systray Management *
     *********************************/
    initSystray();

    /*************************************************************
     * Connect the input manager to the GUI elements it manages  *
     * Beware initSystray did some connects on input manager too *
     *************************************************************/
    /**
     * Connects on nameChanged()
     * Those connects are different because options can impeach them to trigger.
     **/
    /* Main Interface statusbar */
    connect( THEMIM->getIM(), &InputManager::nameChanged,
             this, &MainInterface::setName );
    /* and title of the Main Interface*/
    if( var_InheritBool( p_intf, "qt-name-in-title" ) )
    {
        connect( THEMIM->getIM(), &InputManager::nameChanged,
                 this, &MainInterface::setVLCWindowsTitle );
    }
    connect( THEMIM, &MainInputManager::inputChanged, this, &MainInterface::onInputChanged );
    connect( THEMIM->getIM(), &InputManager::voutChanged, this, &MainInterface::onVOutChanged );

    /* END CONNECTS ON IM */

    /* VideoWidget connects for asynchronous calls */
    b_videoFullScreen = false;
    connect( this, &MainInterface::askGetVideo,
             this, &MainInterface::getVideoSlot,
             Qt::BlockingQueuedConnection );
    connect( this, &MainInterface::askReleaseVideo,
             this, &MainInterface::releaseVideoSlot,
             Qt::BlockingQueuedConnection );
    connect( this, &MainInterface::askVideoOnTop, this, &MainInterface::setVideoOnTop );

    if( videoWidget )
    {
        if( b_autoresize )
        {
            connect( videoWidget, &VideoWidget::sizeChanged,
                     this, &MainInterface::videoSizeChanged );
        }
        connect( this, &MainInterface::askVideoToResize,
                 this, &MainInterface::setVideoSize );

        connect( this, &MainInterface::askVideoSetFullScreen,
                 this, &MainInterface::setVideoFullScreen );
        connect( this, &MainInterface::askHideMouse,
                 this, &MainInterface::setHideMouse );
    }

    connect( THEDP, &DialogsProvider::toolBarConfUpdated, this, &MainInterface::toolBarConfUpdated );
    installEventFilter( this );

    connect( this, &MainInterface::askToQuit, THEDP, &DialogsProvider::quit );

    connect( this, &MainInterface::askBoss, this, &MainInterface::setBoss );
    connect( this, &MainInterface::askRaise, this, &MainInterface::setRaise );


    connect( THEDP, &DialogsProvider::releaseMouseEvents, this, &MainInterface::voutReleaseMouseEvents ) ;
    /** END of CONNECTS**/


    /************
     * Callbacks
     ************/
    var_AddCallback( p_intf->obj.libvlc, "intf-toggle-fscontrol", IntfShowCB, p_intf );
    var_AddCallback( p_intf->obj.libvlc, "intf-boss", IntfBossCB, p_intf );
    var_AddCallback( p_intf->obj.libvlc, "intf-show", IntfRaiseMainCB, p_intf );
    var_AddCallback( p_intf->obj.libvlc, "key-pressed", VideoTabKeyCB, this );

    /* Register callback for the intf-popupmenu variable */
    var_AddCallback( p_intf->obj.libvlc, "intf-popupmenu", PopupMenuCB, p_intf );


    /* Final Sizing, restoration and placement of the interface */
    if( settings->value( "MainWindow/playlist-visible", false ).toBool() )
        togglePlaylist();

    QVLCTools::restoreWidgetPosition( settings, this, QSize(600, 420) );

    b_interfaceFullScreen = isFullScreen();

    setVisible( !b_hideAfterCreation );

    /* Switch to minimal view if needed, must be called after the show() */
    if( b_minimalView )
        toggleMinimalView( true );

    computeMinimumSize();
}

MainInterface::~MainInterface()
{
    var_DelCallback( p_intf->obj.libvlc, "key-pressed", VideoTabKeyCB, this );
    /* Unsure we hide the videoWidget before destroying it */
    if( stackCentralOldWidget == videoWidget )
        showTab( bgWidget );

    if( videoWidget )
        releaseVideoSlot(true);

    /* Be sure to kill the actionsManager... Only used in the MI and control */
    ActionsManager::killInstance();

    /* Delete the FSC controller */
    delete fullscreenControls;

    /* Save states */

    settings->beginGroup("MainWindow");
    settings->setValue( "pl-dock-status", b_plDocked );

    /* Save playlist state */
    settings->setValue( "playlist-visible", playlistVisible );

    settings->setValue( "adv-controls",
                        getControlsVisibilityStatus() & CONTROLS_ADVANCED );
    settings->setValue( "status-bar-visible", b_statusbarVisible );

    /* Save the stackCentralW sizes */
    settings->setValue( "bgSize", stackWidgetsSizes[bgWidget] );
    settings->setValue( "playlistSize", stackWidgetsSizes[playlistWidget] );
    settings->endGroup();

    /* Save this size */
    QVLCTools::saveWidgetPosition(settings, this);

    /* Unregister callbacks */
    var_DelCallback( p_intf->obj.libvlc, "intf-boss", IntfBossCB, p_intf );
    var_DelCallback( p_intf->obj.libvlc, "intf-show", IntfRaiseMainCB, p_intf );
    var_DelCallback( p_intf->obj.libvlc, "intf-toggle-fscontrol", IntfShowCB, p_intf );
    var_DelCallback( p_intf->obj.libvlc, "intf-popupmenu", PopupMenuCB, p_intf );

    p_intf->p_sys->p_mi = NULL;
}

void MainInterface::computeMinimumSize()
{
    int minWidth = 80;
    if( menuBar()->isVisible() )
        minWidth += controls->sizeHint().width();

    setMinimumWidth( minWidth );
}

/*****************************
 *   Main UI handling        *
 *****************************/
void MainInterface::recreateToolbars()
{
    bool b_adv = getControlsVisibilityStatus() & CONTROLS_ADVANCED;

    delete controls;
    delete inputC;

    controls = new ControlsWidget( p_intf, b_adv, this );
    inputC = new InputControlsWidget( p_intf, this );
    mainLayout->insertWidget( 2, inputC );
    mainLayout->insertWidget( settings->value( "MainWindow/ToolbarPos", false ).toBool() ? 0: 3,
                              controls );

    if( fullscreenControls )
    {
        delete fullscreenControls;
        fullscreenControls = new FullscreenControllerWidget( p_intf, this );
        connect( fullscreenControls, &FullscreenControllerWidget::keyPressed,
                 this, &MainInterface::handleKeyPress );
        THEMIM->requestVoutUpdate();
    }

    setMinimalView( b_minimalView );
}

void MainInterface::reloadPrefs()
{
    i_notificationSetting = var_InheritInteger( p_intf, "qt-notification" );
    b_pauseOnMinimize = var_InheritBool( p_intf, "qt-pause-minimized" );
    if( !var_InheritBool( p_intf, "qt-fs-controller" ) && fullscreenControls )
    {
        delete fullscreenControls;
        fullscreenControls = NULL;
    }
}

void MainInterface::createResumePanel( QWidget *w )
{
    resumePanel = new QWidget( w );
    resumePanel->hide();
    QHBoxLayout *resumePanelLayout = new QHBoxLayout( resumePanel );
    resumePanelLayout->setSpacing( 0 ); resumePanelLayout->setContentsMargins( 0, 0, 0, 0 );

    QLabel *continuePixmapLabel = new QLabel();
    continuePixmapLabel->setPixmap( ImageHelper::loadSvgToPixmap( ":/menu/help.svg" , fontMetrics().height(), fontMetrics().height()) );
    continuePixmapLabel->setContentsMargins( 5, 0, 5, 0 );

    QLabel *continueLabel = new QLabel( qtr( "Do you want to restart the playback where left off?") );

    QToolButton *cancel = new QToolButton( resumePanel );
    cancel->setAutoRaise( true );
    cancel->setText( "X" );

    QPushButton *ok = new QPushButton( qtr( "&Continue" )  );

    resumePanelLayout->addWidget( continuePixmapLabel );
    resumePanelLayout->addWidget( continueLabel );
    resumePanelLayout->addStretch( 1 );
    resumePanelLayout->addWidget( ok );
    resumePanelLayout->addWidget( cancel );

    resumeTimer = new QTimer( resumePanel );
    resumeTimer->setSingleShot( true );
    resumeTimer->setInterval( 6000 );

    connect( resumeTimer, &QTimer::timeout, this, &MainInterface::hideResumePanel );
    connect( cancel, &QToolButton::clicked, this, &MainInterface::hideResumePanel );
    connect( THEMIM->getIM(), &InputManager::resumePlayback, this, &MainInterface::showResumePanel );
    BUTTONACT( ok, resumePlayback );

    w->layout()->addWidget( resumePanel );
}

void MainInterface::showResumePanel( int64_t _time ) {
    // A tab uses its own in-session position, not the global recent-file position.
    if( videoTabStates.contains( currentVideoTabId() ) )
        return;

    int setting = var_InheritInteger( p_intf, "qt-continue" );

    if( setting == 0 )
        return;

    i_resumeTime = _time;

    if( setting == 2)
        resumePlayback();
    else
    {
        if( !isFullScreen() && !isMaximized() && !b_isWindowTiled )
            resizeWindow( width(), height() + resumePanel->height() );
        resumePanel->setVisible(true);
        resumeTimer->start();
    }
}

void MainInterface::hideResumePanel()
{
    if( resumePanel->isVisible() )
    {
        if( !isFullScreen() && !isMaximized() && !b_isWindowTiled )
            resizeWindow( width(), height() - resumePanel->height() );
        resumePanel->hide();
        resumeTimer->stop();
    }
}

void MainInterface::resumePlayback()
{
    if( THEMIM->getIM()->hasInput() ) {
        var_SetInteger( THEMIM->getInput(), "time", i_resumeTime );
    }
    hideResumePanel();
}

void MainInterface::onInputChanged( bool hasInput )
{
    if( hasInput == false )
        return;
    int autoRaise = var_InheritInteger( p_intf, "qt-auto-raise" );
    if ( autoRaise == MainInterface::RAISE_NEVER )
        return;
    if( THEMIM->getIM()->hasVideo() == true )
    {
        if( ( autoRaise & MainInterface::RAISE_VIDEO ) == 0 )
            return;
    }
    else if ( ( autoRaise & MainInterface::RAISE_AUDIO ) == 0 )
        return;
    emit askRaise();
}

void MainInterface::onVOutChanged( bool video )
{
    int autoRaise = var_InheritInteger( p_intf, "qt-auto-raise" );
    if ( video && ( autoRaise & MainInterface::RAISE_VIDEO ) )
        emit askRaise();
}

void MainInterface::createMainWidget( QSettings *creationSettings )
{
    /* Create the main Widget and the mainLayout */
    QWidget *main = new QWidget;
    setCentralWidget( main );
    mainLayout = new QVBoxLayout( main );
    main->setContentsMargins( 0, 0, 0, 0 );
    mainLayout->setSpacing( 0 ); mainLayout->setContentsMargins( 0, 0, 0, 0 );

    createResumePanel( main );
    /* */
    stackCentralW = new QVLCStackedWidget( main );

    /* Bg Cone */
    if ( QDate::currentDate().dayOfYear() >= QT_XMAS_JOKE_DAY
         && var_InheritBool( p_intf, "qt-icon-change" ) )
    {
        bgWidget = new EasterEggBackgroundWidget( p_intf );
        connect( this, SIGNAL( kc_pressed() ), bgWidget, SLOT( animate() ) );
    }
    else
        bgWidget = new BackgroundWidget( p_intf );

    stackCentralW->addWidget( bgWidget );
    if ( !var_InheritBool( p_intf, "qt-bgcone" ) )
        bgWidget->setWithArt( false );
    else
        if ( var_InheritBool( p_intf, "qt-bgcone-expands" ) )
            bgWidget->setExpandstoHeight( true );

    /* And video Outputs */
    if( var_InheritBool( p_intf, "embedded-video" ) )
    {
        videoWidget = new VideoWidget( p_intf, stackCentralW );
        stackCentralW->addWidget( videoWidget );
    }
    mainLayout->insertWidget( 1, stackCentralW );

    stackWidgetsSizes[bgWidget] =
        creationSettings->value( "MainWindow/bgSize", QSize( 600, 0 ) ).toSize();
    /* Resize even if no-auto-resize, because we are at creation */
    resizeStack( stackWidgetsSizes[bgWidget].width(), stackWidgetsSizes[bgWidget].height() );

    /* Create the CONTROLS Widget */
    controls = new ControlsWidget( p_intf,
        creationSettings->value( "MainWindow/adv-controls", false ).toBool(), this );
    inputC = new InputControlsWidget( p_intf, this );

    mainLayout->insertWidget( 2, inputC );
    mainLayout->insertWidget(
        creationSettings->value( "MainWindow/ToolbarPos", false ).toBool() ? 0: 3,
        controls );

    createVideoTabs( main );

    /* Visualisation, disabled for now, they SUCK */
    #if 0
    visualSelector = new VisualSelector( p_intf );
    mainLayout->insertWidget( 0, visualSelector );
    visualSelector->hide();
    #endif


    /* Enable the popup menu in the MI */
    main->setContextMenuPolicy( Qt::CustomContextMenu );
    connect( main, &QWidget::customContextMenuRequested,
             THEDP, &DialogsProvider::setPopupMenu );

    if ( depth() > 8 ) /* 8bit depth has too many issues with opacity */
        /* Create the FULLSCREEN CONTROLS Widget */
        if( var_InheritBool( p_intf, "qt-fs-controller" ) )
        {
            fullscreenControls = new FullscreenControllerWidget( p_intf, this );
            connect( fullscreenControls, &FullscreenControllerWidget::keyPressed,
                     this, &MainInterface::handleKeyPress );
        }

    if ( b_interfaceOnTop )
        setWindowFlags( windowFlags() | Qt::WindowStaysOnTopHint );
}

void MainInterface::createVideoTabs( QWidget *parent )
{
    videoTabRow = new QWidget( parent );
    auto *layout = new QHBoxLayout( videoTabRow );
    layout->setContentsMargins( 4, 2, 4, 0 );

    videoTabs = new QTabBar( videoTabRow );
    videoTabs->setAccessibleName( qtr( "Video tabs" ) );
    videoTabs->setTabsClosable( true );
    videoTabs->setExpanding( false );
    videoTabs->setElideMode( Qt::ElideMiddle );
    videoTabs->setUsesScrollButtons( true );
    videoTabOpenTimer = new QTimer( videoTabRow );
    videoTabOpenTimer->setSingleShot( true );
    connect( videoTabOpenTimer, &QTimer::timeout, this, [this]() { pendingVideoTab = -1; } );
    videoTabFullscreenTimer = new QTimer( this );
    videoTabFullscreenTimer->setSingleShot( true );
    connect( videoTabFullscreenTimer, &QTimer::timeout, this, [this]() {
        // A failed or audio-only input cannot replace a fullscreen video output.
        if( b_videoFullScreen && !THEMIM->getIM()->hasVideo() )
            setVideoFullScreen( false );
    });
    layout->addWidget( videoTabs, 1 );

    auto *add = new QToolButton( videoTabRow );
    add->setText( QStringLiteral( "+" ) );
    add->setAccessibleName( qtr( "New video tab" ) );
    add->setToolTip( add->accessibleName() );
    layout->addWidget( add );
    mainLayout->insertWidget( mainLayout->indexOf( stackCentralW ), videoTabRow );

    emptyVideoTabPage = new QWidget( stackCentralW );
    emptyVideoTabPage->setAcceptDrops( true );
    emptyVideoTabPage->installEventFilter( this );
    auto *emptyLayout = new QVBoxLayout( emptyVideoTabPage );
    emptyLayout->setContentsMargins( 24, 24, 24, 24 );
    auto *hint = new QLabel( qtr( "Drop a video file here" ), emptyVideoTabPage );
    hint->setAlignment( Qt::AlignCenter );
    hint->setWordWrap( true );
    auto *open = new QPushButton( qtr( "Open" ), emptyVideoTabPage );
    emptyLayout->addStretch();
    emptyLayout->addWidget( hint );
    emptyLayout->addWidget( open, 0, Qt::AlignHCenter );
    emptyLayout->addStretch();
    stackCentralW->addWidget( emptyVideoTabPage );

    connect( add, &QToolButton::clicked, this, &MainInterface::addEmptyVideoTab );
    add->setContextMenuPolicy( Qt::CustomContextMenu );
    connect( add, &QToolButton::customContextMenuRequested, this, [this, add]( const QPoint &pos ) {
        QMenu menu( add );
        auto *reset = menu.addAction( qtr( "Ask again when dropping videos" ) );
        reset->setEnabled( videoDropMode() != VideoDropMode::Ask );
        if( menu.exec( add->mapToGlobal( pos ) ) == reset )
        {
            settings->remove( QStringLiteral( "MainWindow/video-drop-mode" ) );
            settings->sync();
        }
    });
    connect( open, &QPushButton::clicked, this, &MainInterface::chooseVideoTabFile );
    connect( videoTabs, &QTabBar::currentChanged, this, &MainInterface::activateVideoTab );
    connect( videoTabs, &QTabBar::tabBarClicked, this, [this]( int index ) {
        // currentChanged handles clicks that select a different tab.
        if( index >= 0 && index == videoTabs->currentIndex() )
            activateVideoTab( index );
    });
    connect( videoTabs, &QTabBar::tabCloseRequested, this, &MainInterface::closeVideoTab );
    connect( THEMIM, &MainInputManager::playlistItemRemoved,
             this, &MainInterface::forgetVideoTab );
    connect( THEMIM, &MainInputManager::inputChanged, this, &MainInterface::syncVideoTab );
    connect( THEMIM->getIM(), &InputManager::playingStatusChanged,
             this, &MainInterface::restoreVideoTab );

    // The tab strip itself is hidden in fullscreen; the window shortcut is not.
    auto *next = new QShortcut( QKeySequence( Qt::CTRL | Qt::Key_Tab ), this );
    auto *prev = new QShortcut( QKeySequence( Qt::CTRL | Qt::SHIFT | Qt::Key_Tab ), this );
    next->setAutoRepeat( false );
    prev->setAutoRepeat( false );
    connect( next, &QShortcut::activated, this, [this]() { cycleVideoTabs( 1 ); } );
    connect( prev, &QShortcut::activated, this, [this]() { cycleVideoTabs( -1 ); } );
}

void MainInterface::cycleVideoTabs( int direction )
{
    const int count = videoTabs->count();
    const int selected = videoTabs->currentIndex();
    if( count < 2 || selected < 0 || QApplication::activeModalWidget() )
        return;

    bool fullscreenVideo = b_videoFullScreen;
    if( !fullscreenVideo )
    {
        // Also cover a standalone native video output (no embedded Qt window).
        if( auto *vout = THEMIM->getVout() )
        {
            fullscreenVideo = var_GetBool( vout, "fullscreen" );
            vlc_object_release( vout );
        }
    }
    const bool skipEmpty = fullscreenVideo || isFullScreen();
    const int step = direction < 0 ? -1 : 1;
    for( int offset = 1; offset < count; ++offset )
    {
        const int index = ( selected + count + step * offset ) % count;
        if( skipEmpty && videoTabs->tabData( index ).toInt() < 0 )
            continue;
        if( fullscreenVideo )
        {
            // The replacement output inherits fullscreen from the playlist.
            var_SetBool( THEPL, "fullscreen", true );
            videoTabFullscreenTimer->start( 5000 );
        }
        videoTabs->setCurrentIndex( index );
        return;
    }
}

int MainInterface::insertEmptyVideoTab()
{
    const QSignalBlocker block( videoTabs );
    const int index = videoTabs->addTab( qtr( "New video tab" ) );
    videoTabs->setTabData( index, nextEmptyVideoTabId-- );
    return index;
}

void MainInterface::addEmptyVideoTab()
{
    const int index = insertEmptyVideoTab();
    {
        const QSignalBlocker block( videoTabs );
        videoTabs->setCurrentIndex( index );
    }
    activateVideoTab( index );
}

int MainInterface::selectedEmptyVideoTab() const
{
    const int index = videoTabs->currentIndex();
    const int id = index >= 0 ? videoTabs->tabData( index ).toInt() : -1;
    return id < -1 ? id : -1;
}

void MainInterface::chooseVideoTabFile()
{
    const int id = selectedEmptyVideoTab();
    if( id == -1 )
        return;

    const QString path = QFileDialog::getOpenFileName( this, qtr( "Open File" ) );
    if( !path.isEmpty() )
        openVideoTabFile( id, path );
}

bool MainInterface::openVideoTabFile( int tabId, const QString &path )
{
    const int index = videoTabIndex( tabId );
    const QFileInfo file( path );
    if( index < 0 || !file.isFile() )
        return false;

    const QByteArray uri = QUrl::fromLocalFile( file.absoluteFilePath() ).toEncoded();
    const QString name = file.fileName();
    input_item_t *input = input_item_New( uri.constData(), qtu( name ) );
    if( !input )
        return false;

    playlist_Lock( THEPL );
    const playlist_item_t *item = playlist_NodeAddInput( THEPL, input, THEPL->p_playing,
                                                         PLAYLIST_END );
    const int id = item ? item->i_id : -1;
    if( item && tabId >= 0 )
    {
        // Remove the previous playlist entry, not its file. Changing tabs does not do this.
        if( pendingVideoTab == tabId )
        {
            pendingVideoTab = -1;
            videoTabOpenTimer->stop();
            playlist_Control( THEPL, PLAYLIST_STOP, pl_Locked );
        }
        if( playlist_item_t *previous = playlist_ItemGetById( THEPL, tabId ) )
            playlist_NodeDelete( THEPL, previous );
    }
    playlist_Unlock( THEPL );
    input_item_Release( input );
    if( id < 0 )
        return false;

    videoTabStates.remove( tabId );
    videoTabStates.insert( id, VideoTabState() );
    QString label = name;
    videoTabs->setTabText( index, label.replace( '&', "&&" ) );
    videoTabs->setTabToolTip( index, file.absoluteFilePath() );
    videoTabs->setTabData( index, id );
    {
        const QSignalBlocker block( videoTabs );
        videoTabs->setCurrentIndex( index );
    }
    activateVideoTab( index );
    return true;
}

MainInterface::VideoDropMode MainInterface::videoDropMode() const
{
    const int saved = settings->value( QStringLiteral( "MainWindow/video-drop-mode" ) ).toInt();
    if( saved == static_cast<int>( VideoDropMode::Current ) )
        return VideoDropMode::Current;
    if( saved == static_cast<int>( VideoDropMode::NewTab ) )
        return VideoDropMode::NewTab;
    return VideoDropMode::Ask;
}

bool MainInterface::queueVideoDrop( QDropEvent *event )
{
    const auto urls = event->mimeData()->urls();
    if( urls.size() != 1 || !urls.front().isLocalFile() ||
        !( event->possibleActions() & Qt::CopyAction ) )
        return false;

    const QFileInfo file( urls.front().toLocalFile() );
    const auto suffix = file.suffix().toLower();
    static const char *const videoExtensions[] = { EXTENSIONS_VIDEO_CSV };
    bool isVideo = false;
    for( const char *extension : videoExtensions )
        if( suffix == QLatin1String( extension ) )
        {
            isVideo = true;
            break;
        }
    if( !isVideo || !file.isFile() )
        return false;

    // Release the OS drag operation before presenting a modal dialog.
    if( videoDropPending )
    {
        event->ignore();
        return true;
    }
    videoDropPending = true;
    const int index = videoTabs->currentIndex();
    const int tabId = index >= 0 ? videoTabs->tabData( index ).toInt() : -1;
    const QString path = file.absoluteFilePath();
    QTimer::singleShot( 0, this, [this, path, tabId]() {
        openDroppedVideo( path, tabId );
        videoDropPending = false;
    });
    event->setDropAction( Qt::CopyAction );
    event->accept();
    return true;
}

void MainInterface::openDroppedVideo( const QString &path, int currentId )
{
    auto mode = videoDropMode();
    bool remember = false;
    if( mode == VideoDropMode::Ask )
    {
        QMessageBox dialog( QMessageBox::Question, qtr( "Where to open the video?" ),
                            QFileInfo( path ).fileName(), QMessageBox::Cancel, this );
        dialog.setTextFormat( Qt::PlainText );
        auto *current = dialog.addButton( qtr( "In the current tab" ), QMessageBox::AcceptRole );
        auto *newTab = dialog.addButton( qtr( "In a new tab" ), QMessageBox::ActionRole );
        auto *save = new QCheckBox( qtr( "Remember my choice" ), &dialog );
        dialog.setCheckBox( save );
        dialog.setDefaultButton( current );
        dialog.exec();
        if( dialog.clickedButton() == current )
            mode = VideoDropMode::Current;
        else if( dialog.clickedButton() == newTab )
            mode = VideoDropMode::NewTab;
        else
            return;
        remember = save->isChecked();
    }

    const bool create = mode == VideoDropMode::NewTab || videoTabIndex( currentId ) < 0;
    const int targetId = create ? videoTabs->tabData( insertEmptyVideoTab() ).toInt() : currentId;
    if( !openVideoTabFile( targetId, path ) )
    {
        if( create )
            forgetVideoTab( targetId );
        return;
    }
    if( remember )
    {
        settings->setValue( QStringLiteral( "MainWindow/video-drop-mode" ),
                            static_cast<int>( mode ) );
        settings->sync();
    }
}

int MainInterface::videoTabIndex( int playlistId ) const
{
    for( int i = 0; i < videoTabs->count(); ++i )
        if( videoTabs->tabData( i ).toInt() == playlistId )
            return i;
    return -1;
}

void MainInterface::activateVideoTab( int index )
{
    if( index < 0 )
        return;

    const int id = videoTabs->tabData( index ).toInt();
    if( pendingVideoTab == id )
        return;

    const bool empty = id < -1;
    playlist_Lock( THEPL );
    playlist_item_t *target = empty ? nullptr : playlist_ItemGetById( THEPL, id );
    const bool hasTarget = target != nullptr;
    if( empty || hasTarget )
    {
        input_thread_t *current = playlist_CurrentInputLocked( THEPL );
        playlist_item_t *source = current
            ? playlist_ItemGetByInput( THEPL, input_GetItem( current ) ) : nullptr;
        if( source && source != target && source->i_id != pendingVideoTab )
        {
            auto tab = videoTabStates.find( source->i_id );
            const int state = var_GetInteger( current, "state" );
            if( tab != videoTabStates.end() && ( state == PLAYING_S || state == PAUSE_S ) )
            {
                tab->time = qMax<int64_t>( 0, var_GetInteger( current, "time" ) );
                tab->paused = state == PAUSE_S;
            }
        }
        if( current )
            vlc_object_release( current );
        if( empty )
        {
            pendingVideoTab = -1;
            videoTabOpenTimer->stop();
            playlist_Control( THEPL, PLAYLIST_STOP, pl_Locked );
        }
        else if( source != target || ( pendingVideoTab != -1 && pendingVideoTab != id ) )
        {
            pendingVideoTab = id;
            videoTabOpenTimer->start( 20000 );
            playlist_ViewPlay( THEPL, THEPL->p_playing, target );
        }
    }
    playlist_Unlock( THEPL );

    if( empty )
    {
        hideResumePanel();
        stackWidgetsSizes[emptyVideoTabPage] = stackCentralW->size().expandedTo( QSize( 360, 190 ) );
        showTab( emptyVideoTabPage );
    }
    else if( hasTarget && stackCentralW->currentWidget() == emptyVideoTabPage )
        showTab( bgWidget );
}

int MainInterface::currentVideoTabId() const
{
    input_thread_t *input = THEMIM->getInput();
    if( !input )
        return -1;

    playlist_Lock( THEPL );
    const playlist_item_t *item = playlist_ItemGetByInput( THEPL, input_GetItem( input ) );
    const int id = item ? item->i_id : -1;
    playlist_Unlock( THEPL );
    return id;
}

void MainInterface::syncVideoTab( bool hasInput )
{
    if( selectedEmptyVideoTab() != -1 )
    {
        if( !hasInput )
            showTab( emptyVideoTabPage );
        return;
    }
    if( !hasInput )
        return;

    const int index = videoTabIndex( currentVideoTabId() );
    if( index >= 0 && pendingVideoTab < 0 )
    {
        const QSignalBlocker block( videoTabs );
        videoTabs->setCurrentIndex( index );
    }
    restoreVideoTab( var_GetInteger( THEMIM->getInput(), "state" ) );
}

void MainInterface::restoreVideoTab( int state )
{
    if( pendingVideoTab < 0 ||
        ( state != PLAYING_S && state != PAUSE_S && state != ERROR_S ) )
        return;

    input_thread_t *input = THEMIM->getInput();
    if( !input )
        return;

    if( currentVideoTabId() != pendingVideoTab )
        return;

    const auto tab = videoTabStates.value( pendingVideoTab );
    pendingVideoTab = -1;
    videoTabOpenTimer->stop();
    if( state == ERROR_S )
        return;
    if( tab.time > 0 && var_GetBool( input, "can-seek" ) )
        var_SetInteger( input, "time", tab.time );
    if( tab.paused && state != PAUSE_S )
        var_SetInteger( input, "state", PAUSE_S );
}

void MainInterface::forgetVideoTab( int id )
{
    const int index = videoTabIndex( id );
    if( index < 0 )
        return;

    if( pendingVideoTab == id )
    {
        pendingVideoTab = -1;
        videoTabOpenTimer->stop();
    }
    videoTabStates.remove( id );
    const QSignalBlocker block( videoTabs );
    videoTabs->removeTab( index );
}

void MainInterface::closeVideoTab( int index )
{
    if( index < 0 || index >= videoTabs->count() )
        return;

    const int id = videoTabs->tabData( index ).toInt();
    const bool wasSelected = index == videoTabs->currentIndex();
    const bool wasPending = id == pendingVideoTab;
    forgetVideoTab( id );

    playlist_Lock( THEPL );
    playlist_item_t *item = id >= 0 ? playlist_ItemGetById( THEPL, id ) : nullptr;
    if( item )
    {
        const bool interruptsSwitch = pendingVideoTab >= 0 &&
                                      playlist_CurrentPlayingItem( THEPL ) == item;
        if( wasPending )
            playlist_Control( THEPL, PLAYLIST_STOP, pl_Locked );
        playlist_NodeDelete( THEPL, item );
        if( interruptsSwitch )
        {
            playlist_item_t *next = playlist_ItemGetById( THEPL, pendingVideoTab );
            if( next )
                playlist_ViewPlay( THEPL, THEPL->p_playing, next );
        }
    }
    playlist_Unlock( THEPL );
    if( wasSelected )
    {
        if( videoTabs->currentIndex() >= 0 )
            activateVideoTab( videoTabs->currentIndex() );
        else if( stackCentralW->currentWidget() == emptyVideoTabPage )
            showTab( bgWidget );
    }
}

inline void MainInterface::initSystray()
{
    bool b_systrayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    bool b_systrayWanted = var_InheritBool( p_intf, "qt-system-tray" );

    if( var_InheritBool( p_intf, "qt-start-minimized") )
    {
        if( b_systrayAvailable )
        {
            b_systrayWanted = true;
            b_hideAfterCreation = true;
        }
        else
            msg_Err( p_intf, "cannot start minimized without system tray bar" );
    }

    if( b_systrayAvailable && b_systrayWanted )
        createSystray();
}

#ifndef QT_NO_STATUSBAR
inline void MainInterface::createStatusBar()
{
    /****************
     *  Status Bar  *
     ****************/
    /* Widgets Creation*/
    QStatusBar *statusBarr = statusBar();

    TimeLabel *timeLabel = new TimeLabel( p_intf );
    nameLabel = new ClickableQLabel();
    nameLabel->setTextInteractionFlags( Qt::TextSelectableByMouse
                                      | Qt::TextSelectableByKeyboard );
    SpeedLabel *speedLabel = new SpeedLabel( p_intf, this );

    /* Styling those labels */
    timeLabel->setFrameStyle( QFrame::Sunken | QFrame::Panel );
    speedLabel->setFrameStyle( QFrame::Sunken | QFrame::Panel );
    nameLabel->setFrameStyle( QFrame::Sunken | QFrame::StyledPanel);
    auto updateStyle = [=]() {
        timeLabel->setStyleSheet(
            "QLabel:hover { color: black; background-color: rgba(255, 255, 255, 50%) }" );
        speedLabel->setStyleSheet(
            "QLabel:hover { color: black; background-color: rgba(255, 255, 255, 50%) }" );
        /* pad both label and its tooltip */
        nameLabel->setStyleSheet( "padding-left: 5px; padding-right: 5px;" );

    };
    updateStyle();
//same as Qt::AA_UseStyleSheetPropagationInWidgetStyles
#if !HAS_QT57
    connect(qApp, &QApplication::paletteChanged, this, [updateStyle](){
        updateStyle();
    });
#endif

    /* and adding those */
    statusBarr->addWidget( nameLabel, 8 );
    statusBarr->addPermanentWidget( speedLabel, 0 );
    statusBarr->addPermanentWidget( timeLabel, 0 );

    connect( nameLabel, SIGNAL( doubleClicked() ), THEDP, SLOT( epgDialog() ) );
    /* timeLabel behaviour:
       - double clicking opens the goto time dialog
       - right-clicking and clicking just toggle between remaining and
         elapsed time.*/
    connect( timeLabel, &TimeLabel::doubleClicked, THEDP, &DialogsProvider::gotoTimeDialog );

#ifndef QT_NO_STATUSBAR
    connect( THEMIM->getIM(), &InputManager::encryptionChanged,
             this, &MainInterface::showCryptedLabel );
#endif

    /* This shouldn't be necessary, but for somehow reason, the statusBarr
       starts at height of 20px and when a text is shown it needs more space.
       But, as the QMainWindow policy doesn't allow statusBar to change QMW's
       geometry, we need to force a height. If you have a better idea, please
       tell me -- jb
     */
    statusBarr->setFixedHeight( statusBarr->sizeHint().height() + 2 );
}
#endif

/**********************************************************************
 * Handling of sizing of the components
 **********************************************************************/

void MainInterface::debug()
{
#ifdef DEBUG_INTF
    if( controls ) {
        msg_Dbg( p_intf, "Controls size: %i - %i", controls->size().height(), controls->size().width() );
        msg_Dbg( p_intf, "Controls minimumsize: %i - %i", controls->minimumSize().height(), controls->minimumSize().width() );
        msg_Dbg( p_intf, "Controls sizeHint: %i - %i", controls->sizeHint().height(), controls->sizeHint().width() );
    }

    msg_Dbg( p_intf, "size: %i - %i", size().height(), size().width() );
    msg_Dbg( p_intf, "sizeHint: %i - %i", sizeHint().height(), sizeHint().width() );
    msg_Dbg( p_intf, "minimumsize: %i - %i", minimumSize().height(), minimumSize().width() );

    msg_Dbg( p_intf, "Stack size: %i - %i", stackCentralW->size().height(), stackCentralW->size().width() );
    msg_Dbg( p_intf, "Stack sizeHint: %i - %i", stackCentralW->sizeHint().height(), stackCentralW->sizeHint().width() );
    msg_Dbg( p_intf, "Central size: %i - %i", centralWidget()->size().height(), centralWidget()->size().width() );
#endif
}

inline void MainInterface::showVideo() { showTab( videoWidget ); }
inline void MainInterface::restoreStackOldWidget( bool video_closing )
            { showTab( stackCentralOldWidget, video_closing ); }

inline void MainInterface::showTab( QWidget *widget, bool video_closing )
{
    if ( !widget ) widget = bgWidget; /* trying to restore a null oldwidget */
#ifdef DEBUG_INTF
    if ( stackCentralOldWidget )
        msg_Dbg( p_intf, "Old stackCentralOldWidget %s at index %i",
                 stackCentralOldWidget->metaObject()->className(),
                 stackCentralW->indexOf( stackCentralOldWidget ) );
    msg_Dbg( p_intf, "ShowTab request for %s", widget->metaObject()->className() );
#endif
    if ( stackCentralW->currentWidget() == widget )
        return;

    /* fixing when the playlist has been undocked after being hidden.
       restoreStackOldWidget() is called when video stops but
       stackCentralOldWidget would still be pointing to playlist */
    if ( widget == playlistWidget && !isPlDocked() )
        widget = bgWidget;

    stackCentralOldWidget = stackCentralW->currentWidget();
    if( !isFullScreen() )
        stackWidgetsSizes[stackCentralOldWidget] = stackCentralW->size();

    /* If we are playing video, embedded */
    if( !video_closing && videoWidget && THEMIM->getIM()->hasVideo() )
    {
        /* Video -> Playlist */
        if( videoWidget == stackCentralOldWidget && widget == playlistWidget )
        {
            stackCentralW->removeWidget( videoWidget );
            videoWidget->show(); videoWidget->raise();
        }

        /* Playlist -> Video */
        if( playlistWidget == stackCentralOldWidget && widget == videoWidget )
        {
            playlistWidget->artContainer->removeWidget( videoWidget );
            videoWidget->show(); videoWidget->raise();
            stackCentralW->addWidget( videoWidget );
        }

        /* Embedded playlist -> Non-embedded playlist */
        if( bgWidget == stackCentralOldWidget && widget == videoWidget )
        {
            /* In rare case when video is started before the interface */
            if( playlistWidget != NULL )
                playlistWidget->artContainer->removeWidget( videoWidget );
            videoWidget->show(); videoWidget->raise();
            stackCentralW->addWidget( videoWidget );
            stackCentralW->setCurrentWidget( videoWidget );
        }
    }

    stackCentralW->setCurrentWidget( widget );
    if( b_autoresize )
        resizeStack( stackWidgetsSizes[widget].width(), stackWidgetsSizes[widget].height() );

#ifdef DEBUG_INTF
    msg_Dbg( p_intf, "Stack state changed to %s, index %i",
              stackCentralW->currentWidget()->metaObject()->className(),
              stackCentralW->currentIndex() );
    msg_Dbg( p_intf, "New stackCentralOldWidget %s at index %i",
              stackCentralOldWidget->metaObject()->className(),
              stackCentralW->indexOf( stackCentralOldWidget ) );
#endif

    /* This part is done later, to account for the new pl size */
    if( !video_closing && videoWidget && THEMIM->getIM()->hasVideo() &&
        videoWidget == stackCentralOldWidget && widget == playlistWidget )
    {
        playlistWidget->artContainer->addWidget( videoWidget );
        playlistWidget->artContainer->setCurrentWidget( videoWidget );
    }
}

void MainInterface::toggleFSC()
{
   if( !fullscreenControls ) return;

   IMEvent *eShow = new IMEvent( IMEvent::FullscreenControlToggle );
   QApplication::postEvent( fullscreenControls, eShow );
}

/****************************************************************************
 * Video Handling
 ****************************************************************************/

/**
 * NOTE:
 * You must not change the state of this object or other Qt UI objects,
 * from the video output thread - only from the Qt UI main loop thread.
 * All window provider queries must be handled through signals or events.
 * That's why we have all those emit statements...
 */
bool MainInterface::getVideo( struct vout_window_t *p_wnd,
                              unsigned int i_width, unsigned int i_height,
                              bool fullscreen )
{
    bool result;

    /* This is a blocking call signal. Results are stored directly in the
     * vout_window_t and boolean pointers. Beware of deadlocks! */
    emit askGetVideo( p_wnd, i_width, i_height, fullscreen, &result );
    return result;
}

void MainInterface::getVideoSlot( struct vout_window_t *p_wnd,
                                  unsigned i_width, unsigned i_height,
                                  bool fullscreen, bool *res )
{
    /* Hidden or minimized, activate */
    if( isHidden() || isMinimized() )
        toggleUpdateSystrayMenu();

    /* Request the videoWidget */
    if ( !videoWidget )
    {
        videoWidget = new VideoWidget( p_intf, stackCentralW );
        stackCentralW->addWidget( videoWidget );
    }
    *res = videoWidget->request( p_wnd );
    if( *res ) /* The videoWidget is available */
    {
        const bool switching = videoTabFullscreenTimer->isActive();
        if( switching )
            videoTabFullscreenTimer->stop();
        if( !switching || !b_videoFullScreen )
            setVideoFullScreen( fullscreen || switching );

        /* Consider the video active now */
        showVideo();

        /* Ask videoWidget to resize correctly, if we are in normal mode */
        if( b_autoresize ) {
#if HAS_QT56
            qreal factor = videoWidget->devicePixelRatioF();

            i_width = qRound( (qreal) i_width / factor );
            i_height = qRound( (qreal) i_height / factor );
#endif

            videoWidget->setSize( i_width, i_height );
        }
    }
}

/* Asynchronous call from the WindowClose function */
void MainInterface::releaseVideo( void )
{
    emit askReleaseVideo(false);
}

/* Function that is CONNECTED to the previous emit */
void MainInterface::releaseVideoSlot( bool forced )
{
    /* This function is called when the embedded video window is destroyed,
     * or in the rare case that the embedded window is still here but the
     * Qt interface exits. */
    assert( videoWidget );
    videoWidget->release( forced );
    setVideoOnTop( false );
    // The old output can be destroyed before the next tab creates its output.
    if( forced || !videoTabFullscreenTimer->isActive() )
        setVideoFullScreen( false );
    hideResumePanel();

    if( stackCentralW->currentWidget() == videoWidget )
        restoreStackOldWidget( true );
    else if( playlistWidget &&
             playlistWidget->artContainer->currentWidget() == videoWidget )
    {
        playlistWidget->artContainer->setCurrentIndex( 0 );
        stackCentralW->addWidget( videoWidget );
    }

    /* We don't want to have a blank video to popup */
    stackCentralOldWidget = bgWidget;
}

// The provided size is in physical pixels, coming from the core.
void MainInterface::setVideoSize( unsigned int w, unsigned int h )
{
    if (!isFullScreen() && !isMaximized() )
    {
        /* Resize video widget to video size, or keep it at the same
         * size. Call setSize() either way so that vout_window_ReportSize
         * will always get called.
         * If the video size is too large for the screen, resize it
         * to the screen size.
         */
        if (b_autoresize)
        {
            QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
#if HAS_QT56
            float factor = videoWidget->devicePixelRatioF();
#else
            float factor = 1.0f;
#endif
            if( (float)h / factor > screen.height() )
            {
                w = screen.width();
                h = screen.height();
                if( !b_minimalView )
                {
                    if( menuBar()->isVisible() )
                        h -= menuBar()->height();
                    if( controls->isVisible() )
                        h -= controls->height();
#ifndef QT_NO_STATUSBAR
                    if( statusBar()->isVisible() )
                        h -= statusBar()->height();
#endif
                    if( inputC->isVisible() )
                        h -= inputC->height();
                }
                h -= style()->pixelMetric(QStyle::PM_TitleBarHeight);
                h -= style()->pixelMetric(QStyle::PM_LayoutBottomMargin);
                h -= 2 * style()->pixelMetric(QStyle::PM_DefaultFrameWidth);
            }
            else
            {
                // Convert the size in logical pixels
                w = qRound( (float)w / factor );
                h = qRound( (float)h / factor );
                msg_Dbg( p_intf, "Logical video size: %ux%u", w, h );
            }
            videoWidget->setSize( w, h );
        }
        else
            videoWidget->setSize( videoWidget->width(), videoWidget->height() );
    }
}

void MainInterface::videoSizeChanged( int w, int h )
{
    if( !playlistWidget || playlistWidget->artContainer->currentWidget() != videoWidget )
        resizeStack( w, h );
}

void MainInterface::setVideoFullScreen( bool fs )
{
    if( !fs )
        videoTabFullscreenTimer->stop();
    b_videoFullScreen = fs;
    if( fs )
    {
        videoTabRow->hide();
        int numscreen = var_InheritInteger( p_intf, "qt-fullscreen-screennumber" );

        if ( numscreen >= 0 && numscreen < QGuiApplication::screens().length() )
        {
            if( fullscreenControls )
                fullscreenControls->setTargetScreen( numscreen );

            QRect screenres = QGuiApplication::screens()[ numscreen ]->geometry();
            lastWinScreen = windowHandle()->screen();
            windowHandle()->setScreen(QGuiApplication::screens()[numscreen]);

            /* To be sure window is on proper-screen in xinerama */
            if( !screenres.contains( pos() ) )
            {
                lastWinPosition = pos();
                lastWinSize = size();
                msg_Dbg( p_intf, "Moving video to correct position");
                move( QPoint( screenres.x(), screenres.y() ) );
            }
        }

        if( playlistWidget != NULL && playlistWidget->artContainer->currentWidget() == videoWidget )
            showTab( videoWidget );

        /* we won't be able to get its windowed sized once in fullscreen, so update it now */
        stackWidgetsSizes[stackCentralW->currentWidget()] = stackCentralW->size();

        /* */
        displayNormalView();
        setInterfaceFullScreen( true );
    }
    else
    {
        setMinimalView( b_minimalView );
        setInterfaceFullScreen( b_interfaceFullScreen );
        if( lastWinScreen != NULL )
            windowHandle()->setScreen(lastWinScreen);
        if( lastWinPosition.isNull() == false )
        {
            move( lastWinPosition );
            resizeWindow( lastWinSize.width(), lastWinSize.height() );
            lastWinPosition = QPoint();
            lastWinSize = QSize();
        }

    }
    videoWidget->sync();
}

void MainInterface::setHideMouse( bool hide )
{
    videoWidget->setCursor( hide ? Qt::BlankCursor : Qt::ArrowCursor );
}

/* Slot to change the video always-on-top flag.
 * Emit askVideoOnTop() to invoke this from other thread. */
void MainInterface::setVideoOnTop( bool on_top )
{
    //don't apply changes if user has already sets its interface on top
    if ( b_interfaceOnTop )
        return;

    Qt::WindowFlags oldflags = windowFlags(), newflags;

    if( on_top )
        newflags = oldflags | Qt::WindowStaysOnTopHint;
    else
        newflags = oldflags & ~Qt::WindowStaysOnTopHint;
    if( newflags != oldflags && !b_videoFullScreen )
    {
        setWindowFlags( newflags );
        show(); /* necessary to apply window flags */
    }
}

void MainInterface::setInterfaceAlwaysOnTop( bool on_top )
{
    b_interfaceOnTop = on_top;
    Qt::WindowFlags oldflags = windowFlags(), newflags;

    if( on_top )
        newflags = oldflags | Qt::WindowStaysOnTopHint;
    else
        newflags = oldflags & ~Qt::WindowStaysOnTopHint;
    if( newflags != oldflags && !b_videoFullScreen )
    {
        setWindowFlags( newflags );
        show(); /* necessary to apply window flags */
    }
}

/* Asynchronous call from WindowControl function */
int MainInterface::controlVideo( int i_query, va_list args )
{
    switch( i_query )
    {
    case VOUT_WINDOW_SET_SIZE:
    {
        unsigned int i_width  = va_arg( args, unsigned int );
        unsigned int i_height = va_arg( args, unsigned int );

        emit askVideoToResize( i_width, i_height );
        return VLC_SUCCESS;
    }
    case VOUT_WINDOW_SET_STATE:
    {
        unsigned i_arg = va_arg( args, unsigned );
        unsigned on_top = i_arg & VOUT_WINDOW_STATE_ABOVE;

        emit askVideoOnTop( on_top != 0 );
        return VLC_SUCCESS;
    }
    case VOUT_WINDOW_SET_FULLSCREEN:
    {
        bool b_fs = va_arg( args, int );

        emit askVideoSetFullScreen( b_fs );
        return VLC_SUCCESS;
    }
    case VOUT_WINDOW_HIDE_MOUSE:
    {
        bool b_hide = va_arg( args, int );

        emit askHideMouse( b_hide );
        return VLC_SUCCESS;
    }
    default:
        msg_Warn( p_intf, "unsupported control query" );
        return VLC_EGENERIC;
    }
}

/*****************************************************************************
 * Playlist, Visualisation and Menus handling
 *****************************************************************************/
/**
 * Toggle the playlist widget or dialog
 **/
void MainInterface::createPlaylist()
{
    PlaylistDialog *dialog = PlaylistDialog::getInstance( p_intf );

    if( b_plDocked )
    {
        playlistWidget = dialog->exportPlaylistWidget();
        stackCentralW->addWidget( playlistWidget );
        stackWidgetsSizes[playlistWidget] = settings->value( "playlistSize", QSize( 600, 300 ) ).toSize();
    }
    connect( dialog, &PlaylistDialog::visibilityChanged, this, &MainInterface::setPlaylistVisibility );
}

void MainInterface::togglePlaylist()
{
    if( !playlistWidget ) createPlaylist();

    PlaylistDialog *dialog = PlaylistDialog::getInstance( p_intf );
    if( b_plDocked )
    {
        if ( dialog->hasPlaylistWidget() )
            playlistWidget = dialog->exportPlaylistWidget();
        /* Playlist is not visible, show it */
        if( stackCentralW->currentWidget() != playlistWidget )
        {
            if( stackCentralW->indexOf( playlistWidget ) == -1 )
                stackCentralW->addWidget( playlistWidget );
            showTab( playlistWidget );
        }
        else /* Hide it! */
        {
            restoreStackOldWidget();
        }
        playlistVisible = ( stackCentralW->currentWidget() == playlistWidget );
    }
    else
    {
        playlistVisible = !playlistVisible;
        if ( ! dialog->hasPlaylistWidget() )
            dialog->importPlaylistWidget( playlistWidget );
        if ( playlistVisible )
            dialog->show();
        else
            dialog->hide();
    }
    debug();
}

const Qt::Key MainInterface::kc[10] =
{
    Qt::Key_Up, Qt::Key_Up,
    Qt::Key_Down, Qt::Key_Down,
    Qt::Key_Left, Qt::Key_Right, Qt::Key_Left, Qt::Key_Right,
    Qt::Key_B, Qt::Key_A
};

void MainInterface::dockPlaylist( bool p_docked )
{
    if( b_plDocked == p_docked ) return;
    /* some extra check */
    if ( b_plDocked && !playlistWidget ) createPlaylist();

    b_plDocked = p_docked;
    PlaylistDialog *dialog = PlaylistDialog::getInstance( p_intf );

    if( !p_docked ) /* Previously docked */
    {
        playlistVisible = playlistWidget->isVisible();

        /* repositioning the videowidget __before__ exporting the
           playlistwidget into the playlist dialog avoids two unneeded
           calls to the server in the qt library to reparent the underlying
           native window back and forth.
           For Wayland, this is mandatory since reparenting is not implemented.
           For X11 or Windows, this is just an optimization. */
        if ( videoWidget && THEMIM->getIM()->hasVideo() )
            showTab(videoWidget);
        else
            showTab(bgWidget);

        /* playlistwidget exported into the playlist dialog */
        stackCentralW->removeWidget( playlistWidget );
        dialog->importPlaylistWidget( playlistWidget );
        if ( playlistVisible ) dialog->show();
    }
    else /* Previously undocked */
    {
        playlistVisible = dialog->isVisible() && !( videoWidget && THEMIM->getIM()->hasVideo() );
        dialog->hide();
        playlistWidget = dialog->exportPlaylistWidget();
        stackCentralW->addWidget( playlistWidget );

        /* If playlist is invisible don't show it */
        if( playlistVisible ) showTab( playlistWidget );
    }
}

/*
 * displayNormalView is the private function used by
 * the SLOT setVideoFullScreen to restore the menuBar
 * if minimal view is off
 */
void MainInterface::displayNormalView()
{
    menuBar()->setVisible( false );
    controls->setVisible( false );
#ifndef QT_NO_STATUSBAR
    statusBar()->setVisible( false );
#endif
    inputC->setVisible( false );
}

/*
 * setMinimalView is the private function used by
 * the SLOT toggleMinimalView
 */
void MainInterface::setMinimalView( bool b_minimal )
{
    bool b_menuBarVisible = menuBar()->isVisible();
    bool b_controlsVisible = controls->isVisible();
#ifndef QT_NO_STATUSBAR
    bool b_statusBarVisible = statusBar()->isVisible();
#endif
    bool b_inputCVisible = inputC->isVisible();
    const bool tabsVisible = videoTabRow->isVisible();

    if( !isFullScreen() && !isMaximized() && b_minimal && !b_isWindowTiled )
    {
        int i_heightChange = 0;

        if( b_menuBarVisible )
            i_heightChange += menuBar()->height();
        if( b_controlsVisible )
            i_heightChange += controls->height();
#ifndef QT_NO_STATUSBAR
        if( b_statusBarVisible )
            i_heightChange += statusBar()->height();
#endif
        if( b_inputCVisible )
            i_heightChange += inputC->height();
        if( tabsVisible )
            i_heightChange += videoTabRow->height();

        if( i_heightChange != 0 )
            resizeWindow( width(), height() - i_heightChange );
    }

    menuBar()->setVisible( !b_minimal );
    controls->setVisible( !b_minimal );
#ifndef QT_NO_STATUSBAR
    statusBar()->setVisible( !b_minimal && b_statusbarVisible );
#endif
    inputC->setVisible( !b_minimal );
    videoTabRow->setVisible( !b_minimal && !b_videoFullScreen );

    if( !isFullScreen() && !isMaximized() && !b_minimal && !b_isWindowTiled )
    {
        int i_heightChange = 0;

        if( !b_menuBarVisible && menuBar()->isVisible() )
            i_heightChange += menuBar()->height();
        if( !b_controlsVisible && controls->isVisible() )
            i_heightChange += controls->height();
#ifndef QT_NO_STATUSBAR
        if( !b_statusBarVisible && statusBar()->isVisible() )
            i_heightChange += statusBar()->height();
#endif
        if( !b_inputCVisible && inputC->isVisible() )
            i_heightChange += inputC->height();
        if( !tabsVisible && videoTabRow->isVisible() )
            i_heightChange += videoTabRow->height();

        if( i_heightChange != 0 )
            resizeWindow( width(), height() + i_heightChange );
    }
}

/*
 * This public SLOT is used for moving to minimal View Mode
 *
 * If b_minimal is false, then we are normalView
 */
void MainInterface::toggleMinimalView( bool b_minimal )
{
    if( !b_minimalView && b_autoresize ) /* Normal mode */
    {
        if( stackCentralW->currentWidget() == bgWidget )
        {
            if( stackCentralW->height() < 16 )
            {
                resizeStack( stackCentralW->width(), 100 );
            }
        }
    }
    b_minimalView = b_minimal;
    if( !b_videoFullScreen )
    {
        setMinimalView( b_minimalView );
        computeMinimumSize();
    }

    emit minimalViewToggled( b_minimalView );
}

/* toggling advanced controls buttons */
void MainInterface::toggleAdvancedButtons()
{
    controls->toggleAdvanced();
//    if( fullscreenControls ) fullscreenControls->toggleAdvanced();
}

/* Get the visibility status of the controls (hidden or not, advanced or not) */
int MainInterface::getControlsVisibilityStatus()
{
    if( !controls ) return 0;
    return( (controls->isVisible() ? CONTROLS_VISIBLE : CONTROLS_HIDDEN )
            + CONTROLS_ADVANCED * controls->b_advancedVisible );
}

/* Get whether the advanced buttons widget is available
 * (if its actually present in any of the configurable locations).
 */
bool MainInterface::isAdvancedWidgetAvailable()
{
    if( !controls) return false;
    return controls->advancedAvailable();
}

StandardPLPanel *MainInterface::getPlaylistView()
{
    if( !playlistWidget ) return NULL;
    else return playlistWidget->mainView;
}

void MainInterface::setStatusBarVisibility( bool b_visible )
{
#ifndef QT_NO_STATUSBAR
    statusBar()->setVisible( b_visible );
    b_statusbarVisible = b_visible;
    if( controls ) controls->setGripVisible( !b_statusbarVisible );
#endif
}


void MainInterface::setPlaylistVisibility( bool b_visible )
{
    if( isPlDocked() || THEDP->isDying() || (playlistWidget && playlistWidget->isMinimized() ) )
        return;

    playlistVisible = b_visible;
}

/************************************************************************
 * Other stuff
 ************************************************************************/
void MainInterface::setName( const QString& name )
{
    input_name = name; /* store it for the QSystray use */
#ifndef QT_NO_STATUSBAR
    /* Display it in the status bar, but also as a Tooltip in case it doesn't
       fit in the label */
    nameLabel->setText( name );
    nameLabel->setToolTip( name );
#endif // QT_NO_STATUSBAR
}

/**
 * Give the decorations of the Main Window a correct Name.
 * If nothing is given, set it to VLC...
 **/
void MainInterface::setVLCWindowsTitle( const QString& aTitle )
{
    if( aTitle.isEmpty() )
    {
        setWindowTitle( qtr( "VLC media player" ) );
    }
    else
    {
        setWindowTitle( aTitle + " - " + qtr( "VLC media player" ) );
    }
}

void MainInterface::showCryptedLabel( bool b_show )
{
#ifndef QT_NO_STATUSBAR
    if( cryptedLabel == NULL )
    {
        cryptedLabel = new QLabel;
        // The lock icon is not the right one for DRM protection/scrambled.
        //cryptedLabel->setPixmap( QPixmap( ":/lock.svg" ) );
        cryptedLabel->setText( "DRM" );
#ifndef QT_NO_STATUSBAR
        statusBar()->addWidget( cryptedLabel );
#endif
    }

    cryptedLabel->setVisible( b_show );
#endif
}

/*****************************************************************************
 * Systray Icon and Systray Menu
 *****************************************************************************/
/**
 * Create a SystemTray icon and a menu that would go with it.
 * Connects to a click handler on the icon.
 **/
void MainInterface::createSystray()
{
    QIcon iconVLC;
    if( QDate::currentDate().dayOfYear() >= QT_XMAS_JOKE_DAY && var_InheritBool( p_intf, "qt-icon-change" ) )
        iconVLC = QIcon::fromTheme( "vlc-xmas", QIcon( ":/logo/vlc128-xmas.png" ) );
    else
        iconVLC = QIcon::fromTheme( "vlc", QIcon( ":/logo/vlc256.png" ) );
    sysTray = new QSystemTrayIcon( iconVLC, this );
    sysTray->setToolTip( qtr( "VLC media player" ));

    systrayMenu = new QMenu( qtr( "VLC media player" ), this );
    systrayMenu->setIcon( iconVLC );

    VLCMenuBar::updateSystrayMenu( this, p_intf, true );
    sysTray->show();

    connect( sysTray, &QSystemTrayIcon::activated,
             this, &MainInterface::handleSystrayClick );

    /* Connects on nameChanged() */
    connect( THEMIM->getIM(), &InputManager::nameChanged,
             this, &MainInterface::updateSystrayTooltipName );
    /* Connect PLAY_STATUS on the systray */
    connect( THEMIM->getIM(), &InputManager::playingStatusChanged,
             this, &MainInterface::updateSystrayTooltipStatus );
}

void MainInterface::toggleUpdateSystrayMenuWhenVisible(bool)
{
    hide();
}

void MainInterface::resizeWindow(int w, int h)
{
#if ! HAS_QT510 && defined(QT_HAS_X11)
    if( QX11Info::isPlatformX11() )
    {
#if HAS_QT56
        qreal dpr = devicePixelRatioF();
#else
        qreal dpr = devicePixelRatio();
#endif
        QSize size(w, h);
        size = size.boundedTo(maximumSize()).expandedTo(minimumSize());
        /* X11 window managers are not required to accept geometry changes on
         * the top-level window.  Unfortunately, Qt < 5.10 assumes that the
         * change will succeed, and resizes all sub-windows unconditionally.
         * By calling XMoveResizeWindow directly, Qt will not see our change
         * request until the ConfigureNotify event on success
         * and not at all if it is rejected. */
        XResizeWindow( QX11Info::display(), winId(),
                       (unsigned int)size.width() * dpr, (unsigned int)size.height() * dpr);
        return;
    }
#endif
    resize(w, h);
}

/**
 * Updates the Systray Icon's menu and toggle the main interface
 */
void MainInterface::toggleUpdateSystrayMenu(bool requestActivate)
{
    /* If hidden, show it */
    if( requestActivate && isHidden() )
    {
        show();
        activateWindow();
    }
    else if( requestActivate && isMinimized() )
    {
        /* Minimized */
        showNormal();
        activateWindow();
    }
    else if ( !isHidden() && !isMinimized() )
    {
        /* Visible (possibly under other windows) */
        toggleUpdateSystrayMenuWhenVisible(requestActivate);
    }
    if( sysTray )
        VLCMenuBar::updateSystrayMenu( this, p_intf );
}

/* First Item of the systray menu */
void MainInterface::showUpdateSystrayMenu()
{
    if( isHidden() )
        show();
    if( isMinimized() )
        showNormal();
    activateWindow();

    VLCMenuBar::updateSystrayMenu( this, p_intf );
}

/* First Item of the systray menu */
void MainInterface::hideUpdateSystrayMenu()
{
    hide();
    VLCMenuBar::updateSystrayMenu( this, p_intf );
}

/* Click on systray Icon */
void MainInterface::handleSystrayClick(
                                    QSystemTrayIcon::ActivationReason reason )
{
    switch( reason )
    {
        case QSystemTrayIcon::Trigger:
        case QSystemTrayIcon::DoubleClick:
#ifdef Q_OS_MAC
            VLCMenuBar::updateSystrayMenu( this, p_intf );
#else
            toggleUpdateSystrayMenu(true);
#endif
            break;
        case QSystemTrayIcon::MiddleClick:
            sysTray->showMessage( qtr( "VLC media player" ),
                    qtr( "Control menu for the player" ),
                    QSystemTrayIcon::Information, 3000 );
            break;
        default:
            break;
    }
}

/**
 * Updates the name of the systray Icon tooltip.
 * Doesn't check if the systray exists, check before you call it.
 **/
void MainInterface::updateSystrayTooltipName( const QString& name )
{
    if( name.isEmpty() )
    {
        sysTray->setToolTip( qtr( "VLC media player" ) );
    }
    else
    {
        sysTray->setToolTip( name );
        if( ( i_notificationSetting == NOTIFICATION_ALWAYS ) ||
            ( i_notificationSetting == NOTIFICATION_MINIMIZED && (isMinimized() || isHidden()) ) )
        {
            sysTray->showMessage( qtr( "VLC media player" ), name,
                    QSystemTrayIcon::NoIcon, 3000 );
        }
    }

    VLCMenuBar::updateSystrayMenu( this, p_intf );
}

/**
 * Updates the status of the systray Icon tooltip.
 * Doesn't check if the systray exists, check before you call it.
 **/
void MainInterface::updateSystrayTooltipStatus( int i_status )
{
    switch( i_status )
    {
    case PLAYING_S:
        sysTray->setToolTip( input_name );
        break;
    case PAUSE_S:
        sysTray->setToolTip( input_name + " - " + qtr( "Paused") );
        break;
    default:
        sysTray->setToolTip( qtr( "VLC media player" ) );
        break;
    }
    VLCMenuBar::updateSystrayMenu( this, p_intf );
}

void MainInterface::changeEvent(QEvent *event)
{
    if( event->type() == QEvent::WindowStateChange )
    {
        QWindowStateChangeEvent *windowStateChangeEvent = static_cast<QWindowStateChangeEvent*>(event);
        Qt::WindowStates newState = windowState();
        Qt::WindowStates oldState = windowStateChangeEvent->oldState();

        /* b_maximizedView stores if the window was maximized before entering fullscreen.
         * It is set when entering maximized mode, unset when leaving it to normal mode.
         * Upon leaving full screen, if b_maximizedView is set,
         * the window should be maximized again. */
        if( newState & Qt::WindowMaximized &&
            !( oldState & Qt::WindowMaximized ) )
            b_maximizedView = true;

        if( !( newState & Qt::WindowMaximized ) &&
            oldState & Qt::WindowMaximized &&
            !b_videoFullScreen )
            b_maximizedView = false;

        if( !( newState & Qt::WindowFullScreen ) &&
            oldState & Qt::WindowFullScreen &&
            b_maximizedView )
        {
            showMaximized();
            return;
        }

        if( newState & Qt::WindowMinimized )
        {
            b_hasPausedWhenMinimized = false;

            if( THEMIM->getIM()->playingStatus() == PLAYING_S &&
                THEMIM->getIM()->hasVideo() && !THEMIM->getIM()->hasVisualisation() &&
                b_pauseOnMinimize )
            {
                b_hasPausedWhenMinimized = true;
                THEMIM->pause();
            }
        }
        else if( oldState & Qt::WindowMinimized && !( newState & Qt::WindowMinimized ) )
        {
            if( b_hasPausedWhenMinimized )
            {
                THEMIM->play();
            }
        }
    }

    QWidget::changeEvent(event);
}

/************************************************************************
 * D&D Events
 ************************************************************************/
void MainInterface::dropEvent(QDropEvent *event)
{
    if( queueVideoDrop( event ) )
        return;

    // Other files follow VLC's existing behavior.
    if( stackCentralW->currentWidget() == emptyVideoTabPage )
        event->ignore();
    else
        dropEventPlay( event, true );
}

/**
 * dropEventPlay
 *
 * Event called if something is dropped onto a VLC window
 * \param event the event in question
 * \param b_play whether to play the file immediately
 * \param b_playlist true to add to playlist, false to add to media library
 * \return nothing
 */
void MainInterface::dropEventPlay( QDropEvent *event, bool b_play, bool b_playlist )
{
    if( event->possibleActions() & ( Qt::CopyAction | Qt::MoveAction | Qt::LinkAction ) )
       event->setDropAction( Qt::CopyAction );
    else
        return;

    const QMimeData *mimeData = event->mimeData();

    /* D&D of a subtitles file, add it on the fly */
    if( mimeData->urls().count() == 1 && THEMIM->getIM()->hasInput() )
    {
        if( !input_AddSlave( THEMIM->getInput(), SLAVE_TYPE_SPU,
                 qtu( mimeData->urls()[0].toString() ), true, true, true ) )
        {
            event->accept();
            return;
        }
    }

    bool first = b_play;
    foreach( const QUrl &url, mimeData->urls() )
    {
        if( url.isValid() )
        {
            QString mrl = toURI( url.toEncoded().constData() );
#ifdef _WIN32
            QFileInfo info( url.toLocalFile() );
            if( info.exists() && info.isSymLink() )
            {
                QString target = info.symLinkTarget();
                QUrl url;
                if( QFile::exists( target ) )
                {
                    url = QUrl::fromLocalFile( target );
                }
                else
                {
                    url.setUrl( target );
                }
                mrl = toURI( url.toEncoded().constData() );
            }
#endif
            if( mrl.length() > 0 )
            {
                Open::openMRL( p_intf, mrl, first, b_playlist );
                first = false;
            }
        }
    }

    /* Browsers give content as text if you dnd the addressbar,
       so check if mimedata has valid url in text and use it
       if we didn't get any normal Urls()*/
    if( !mimeData->hasUrls() && mimeData->hasText() &&
        QUrl(mimeData->text()).isValid() )
    {
        QString mrl = toURI( mimeData->text() );
        Open::openMRL( p_intf, mrl, first, b_playlist );
    }
    event->accept();
}
void MainInterface::dragEnterEvent(QDragEnterEvent *event)
{
    event->acceptProposedAction();
}
void MainInterface::dragMoveEvent(QDragMoveEvent *event)
{
    event->acceptProposedAction();
}
void MainInterface::dragLeaveEvent(QDragLeaveEvent *event)
{
     event->accept();
}

/************************************************************************
 * Events stuff
 ************************************************************************/
void MainInterface::keyPressEvent( QKeyEvent *e )
{
    handleKeyPress( e );

    /* easter eggs sequence handling */
    if ( e->key() == kc[ i_kc_offset ] )
        i_kc_offset++;
    else
        i_kc_offset = 0;

    if ( i_kc_offset == (sizeof( kc ) / sizeof( Qt::Key )) )
    {
        i_kc_offset = 0;
        emit kc_pressed();
    }
}

void MainInterface::handleKeyPress( QKeyEvent *e )
{
    const auto mods = e->modifiers();
    if( ( e->key() == Qt::Key_Tab || e->key() == Qt::Key_Backtab ) &&
        ( mods == Qt::ControlModifier || mods == ( Qt::ControlModifier | Qt::ShiftModifier ) ) )
    {
        // The separate fullscreen controller also forwards Qt key events here.
        cycleVideoTabs( e->key() == Qt::Key_Backtab || ( mods & Qt::ShiftModifier ) ? -1 : 1 );
        e->accept();
        return;
    }
    if( ( ( e->modifiers() & Qt::ControlModifier ) && ( e->key() == Qt::Key_H ) ) ||
        ( b_minimalView && !b_videoFullScreen && e->key() == Qt::Key_Escape ) )
    {
        toggleMinimalView( !b_minimalView );
        e->accept();
    }
    else if( ( e->modifiers() & Qt::ControlModifier ) && ( e->key() == Qt::Key_K ) &&
        playlistWidget )
    {
        playlistWidget->setSearchFieldFocus();
        e->accept();
    }

    int i_vlck = qtEventToVLCKey( e );
    if( i_vlck > 0 )
    {
        var_SetInteger( p_intf->obj.libvlc, "key-pressed", i_vlck );
        e->accept();
    }
    else
        e->ignore();
}

void MainInterface::wheelEvent( QWheelEvent *e )
{
    int i_vlckey = qtWheelEventToVLCKey( e );
    var_SetInteger( p_intf->obj.libvlc, "key-pressed", i_vlckey );
    e->accept();
}

void MainInterface::closeEvent( QCloseEvent *e )
{
//  hide();
    if ( b_minimalView )
        setMinimalView( false );
    if( videoWidget )
        releaseVideoSlot( true );
    emit askToQuit(); /* ask THEDP to quit, so we have a unique method */
    /* Accept session quit. Otherwise we break the desktop mamager. */
    e->accept();
}

bool MainInterface::eventFilter( QObject *obj, QEvent *event )
{
    if( obj == emptyVideoTabPage &&
        ( event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove ||
          event->type() == QEvent::Drop ) )
    {
        auto *drop = static_cast<QDropEvent *>( event );
        if( event->type() == QEvent::Drop && queueVideoDrop( drop ) )
            return true;

        const auto urls = drop->mimeData()->urls();
        const int id = selectedEmptyVideoTab();
        // Copy is the drag protocol's non-destructive action; VLC only reads the file.
        if( id == -1 || !( drop->possibleActions() & Qt::CopyAction ) ||
            urls.size() != 1 || !urls.front().isLocalFile() ||
            !QFileInfo( urls.front().toLocalFile() ).isFile() )
            drop->ignore();
        else if( event->type() != QEvent::Drop ||
                 openVideoTabFile( id, urls.front().toLocalFile() ) )
        {
            drop->setDropAction( Qt::CopyAction );
            drop->accept();
        }
        else
            drop->ignore();
        return true;
    }

    if ( event->type() == MainInterface::ToolbarsNeedRebuild ) {
        event->accept();
        recreateToolbars();
        return true;
    } else {
        return QObject::eventFilter( obj, event );
    }
}

void MainInterface::toolBarConfUpdated()
{
    QApplication::postEvent( this, new QEvent( MainInterface::ToolbarsNeedRebuild ) );
}

void MainInterface::setInterfaceFullScreen( bool fs )
{
    if( fs )
        setWindowState( windowState() | Qt::WindowFullScreen );
    else
        setWindowState( windowState() & ~Qt::WindowFullScreen );
}
void MainInterface::toggleInterfaceFullScreen()
{
    b_interfaceFullScreen = !b_interfaceFullScreen;
    if( !b_videoFullScreen )
        setInterfaceFullScreen( b_interfaceFullScreen );
    emit fullscreenInterfaceToggled( b_interfaceFullScreen );
}

void MainInterface::emitBoss()
{
    emit askBoss();
}
void MainInterface::setBoss()
{
    THEMIM->pause();
    if( sysTray )
    {
        hide();
    }
    else
    {
        showMinimized();
    }
}

void MainInterface::emitRaise()
{
    emit askRaise();
}
void MainInterface::setRaise()
{
    /* If hidden, show it */
    if( isHidden() )
    {
        show();
    }
    else if( isMinimized() )
    {
        /* Minimized */
        showNormal();
    }

    activateWindow();
    raise();
}

void MainInterface::voutReleaseMouseEvents()
{
    if (videoWidget)
    {
        QPoint pos = QCursor::pos();
        QPoint localpos = videoWidget->mapFromGlobal(pos);
        int buttons = QApplication::mouseButtons();
        int i_button = 1;
        while (buttons != 0)
        {
            if ( (buttons & 1) != 0 )
            {
                QMouseEvent new_e( QEvent::MouseButtonRelease, localpos,
                                   (Qt::MouseButton)i_button, (Qt::MouseButton)i_button, Qt::NoModifier );
                QApplication::sendEvent(videoWidget, &new_e);
            }
            buttons >>= 1;
            i_button <<= 1;
        }

    }
}

/*****************************************************************************
 * PopupMenuCB: callback triggered by the intf-popupmenu playlist variable.
 *  We don't show the menu directly here because we don't want the
 *  caller to block for a too long time.
 *****************************************************************************/
static int PopupMenuCB( vlc_object_t *, const char *,
                        vlc_value_t, vlc_value_t new_val, void *param )
{
    intf_thread_t *p_intf = (intf_thread_t *)param;

    if( p_intf->pf_show_dialog )
    {
        p_intf->pf_show_dialog( p_intf, INTF_DIALOG_POPUPMENU,
                                new_val.b_bool, NULL );
    }

    return VLC_SUCCESS;
}

/*****************************************************************************
 * IntfShowCB: callback triggered by the intf-toggle-fscontrol libvlc variable.
 *****************************************************************************/
static int IntfShowCB( vlc_object_t *, const char *,
                       vlc_value_t, vlc_value_t, void *param )
{
    intf_thread_t *p_intf = (intf_thread_t *)param;
    p_intf->p_sys->p_mi->toggleFSC();

    /* Show event */
     return VLC_SUCCESS;
}

/*****************************************************************************
 * IntfRaiseMainCB: callback triggered by the intf-show-main libvlc variable.
 *****************************************************************************/
static int IntfRaiseMainCB( vlc_object_t *, const char *,
                            vlc_value_t, vlc_value_t, void *param )
{
    intf_thread_t *p_intf = (intf_thread_t *)param;
    p_intf->p_sys->p_mi->emitRaise();

    return VLC_SUCCESS;
}

/*****************************************************************************
 * IntfBossCB: callback triggered by the intf-boss libvlc variable.
 *****************************************************************************/
static int IntfBossCB( vlc_object_t *, const char *,
                       vlc_value_t, vlc_value_t, void *param )
{
    intf_thread_t *p_intf = (intf_thread_t *)param;
    p_intf->p_sys->p_mi->emitBoss();

    return VLC_SUCCESS;
}
