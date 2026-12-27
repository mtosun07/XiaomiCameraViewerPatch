/* The look of the windows of the module. */
#ifndef STYLE_H
#define STYLE_H

static const char WINDOW_STYLE[] =
    "QDialog{background:#ffffff}"
    "*{color:#323232;font-size:12px}"
    "QPushButton{background:#ffffff;border:1px solid #cccccc;border-radius:4px;padding:5px 12px}"
    "QPushButton:hover{border-color:#00bc9c}"
    "QPushButton:disabled{color:#7f7f7f;background:#f2f2f2}"
    "QPushButton#primary{background:#00bc9c;border-color:#00bc9c;color:#ffffff}"
    "QPushButton#primary:disabled{background:#cccccc;border-color:#cccccc}"
    "QComboBox,QTimeEdit,QDateEdit{background:#ffffff;border:1px solid #cccccc;border-radius:4px;padding:4px 6px}"
    "QComboBox QAbstractItemView{background:#ffffff;selection-background-color:#00bc9c}"
    "QCalendarWidget QWidget#qt_calendar_navigationbar{background:#f2f2f2}"
    "QCalendarWidget QAbstractItemView{selection-background-color:#00bc9c;selection-color:#ffffff}"
    "QTreeView,QListWidget{background:#ffffff;border:1px solid #cccccc;outline:0}"
    "QTreeView::item{height:24px;border:0}"
    "QTreeView::item:hover{background:#f5f5f5}"
    "QListWidget::item{padding:6px 8px;border-bottom:1px solid #f2f2f2}"
    "QListWidget::item:hover{background:#f5f5f5}"
    "QTreeView::item:selected,QListWidget::item:selected{background:#d5f3ed;color:#323232}"
    "QListWidget#cameras{border:0}"
    "QListWidget#cameras::item{border:1px solid #cccccc;border-radius:4px;margin:0 8px 6px 0;padding:0 10px}"
    "QListWidget#cameras::item:hover{border-color:#00bc9c;background:#ffffff}"
    "QListWidget#cameras::item:selected{border:2px solid #00bc9c;background:#d5f3ed;padding:0 9px}"
    "QHeaderView::section{background:#f2f2f2;border:0;border-bottom:1px solid #cccccc;padding:5px}"
    "QProgressBar{border:1px solid #cccccc;border-radius:4px;background:#f2f2f2;text-align:center;min-height:16px}"
    "QProgressBar::chunk{background:#00bc9c}"
    "QLabel#hint,QLabel#next_check{color:#7f7f7f}"
    "QLineEdit{border:0;background:transparent}"
    "QLabel#picture{background:#1e1e1e;color:#cccccc;padding:0 12px}"
    "QMenu{background:#ffffff;border:1px solid #cccccc}"
    "QMenu::item{padding:6px 20px}"
    "QMenu::item:selected{background:#d5f3ed}"
    "QMenu::item:disabled{color:#7f7f7f}"
    "QLabel#error{color:#c62828}";
#endif
