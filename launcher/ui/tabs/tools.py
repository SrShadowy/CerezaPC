"""Aba Ferramentas: testes, auditoria e console de execução."""
from PyQt6.QtCore import pyqtSignal
from PyQt6.QtWidgets import QHBoxLayout, QPushButton, QVBoxLayout, QWidget

from core.i18n import tr
from ..components import ConsoleWidget


class ToolsTab(QWidget):
    """Aba de ferramentas de qualidade, auditoria e console de execução."""
    run_tool_requested = pyqtSignal(list)

    def __init__(self, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)

        btn_row = QHBoxLayout()
        btn_sdk_test = QPushButton(tr("SDK Sanity Tests"))
        btn_sdk_test.clicked.connect(lambda: self.run_tool_requested.emit(["tools/qa/sdk_test.sh"]))

        btn_sdk_build = QPushButton("Build SDK C++20")
        btn_sdk_build.clicked.connect(lambda: self.run_tool_requested.emit(["tools/build/build_sdk.sh"]))

        btn_audit = QPushButton(tr("Audit Code"))
        btn_audit.clicked.connect(lambda: self.run_tool_requested.emit(["tools/qa/audit.sh"]))

        btn_perf = QPushButton(tr("Hardware Monitor"))
        btn_perf.clicked.connect(lambda: self.run_tool_requested.emit(["tools/qa/perf_monitor.sh", "5"]))

        btn_row.addWidget(btn_sdk_test)
        btn_row.addWidget(btn_sdk_build)
        btn_row.addWidget(btn_audit)
        btn_row.addWidget(btn_perf)
        layout.addLayout(btn_row)

        self.console = ConsoleWidget(parent=self)
        layout.addWidget(self.console)
