"""Project settings dialog: VxpPower keep-screen options saved into the descriptor."""
from __future__ import annotations

from PySide6.QtWidgets import QCheckBox, QFrame, QHBoxLayout, QLabel, QSpinBox, QVBoxLayout, QWidget

from .custom_dialog import CustomDialog
from .icons import icon


class ProjectSettingsDialog(CustomDialog):
    """Edit the two VxpPower defaults of an existing project.

    The values are written to ``src/vxp_power_config.h`` (build defaults) and to
    ``project.vxp.json`` (IDE-side record) by ProjectStore.update_power_settings.
    """

    def __init__(self, project_name: str, keep_screen_on: bool, idle_dim_seconds: int, parent=None):
        super().__init__("Cài đặt dự án", parent=parent, width=560)
        intro = QLabel(f"Tùy chọn chạy cho dự án “{project_name}”.")
        intro.setObjectName("DialogDescription")
        intro.setWordWrap(True)
        self.add_body_widget(intro)

        card = QFrame()
        card.setObjectName("NativeOptionCard")
        card_layout = QVBoxLayout(card)
        card_layout.setContentsMargins(12, 10, 12, 10)
        card_layout.setSpacing(6)

        self.keep_on = QCheckBox("Giữ màn hình luôn sáng khi chơi")
        self.keep_on.setIcon(icon("fa5s.sun", "#FFD166"))
        self.keep_on.setChecked(bool(keep_screen_on))
        card_layout.addWidget(self.keep_on)
        keep_hint = QLabel(
            "Bật: app xin máy tắt chế độ tiết kiệm đèn nền trong lúc mở. Người chơi vẫn "
            "tắt/mở được trong game và lựa chọn đó được lưu. Tắt: máy tự tắt đèn theo "
            "cài đặt hiển thị."
        )
        keep_hint.setObjectName("DialogHint")
        keep_hint.setWordWrap(True)
        card_layout.addWidget(keep_hint)

        idle_row = QWidget()
        idle_layout = QHBoxLayout(idle_row)
        idle_layout.setContentsMargins(0, 6, 0, 0)
        idle_layout.setSpacing(8)
        idle_layout.addWidget(QLabel("Tự nhả giữ sáng sau"))
        self.idle_spin = QSpinBox()
        self.idle_spin.setRange(0, 3600)
        self.idle_spin.setSuffix(" giây")
        self.idle_spin.setSpecialValueText("Không tự nhả")
        self.idle_spin.setValue(max(0, int(idle_dim_seconds)))
        idle_layout.addWidget(self.idle_spin)
        idle_layout.addStretch(1)
        card_layout.addWidget(idle_row)
        idle_hint = QLabel(
            "0 = giữ sáng đến khi app xuống nền. Giá trị khác: không có phím/chạm trong "
            "khoảng đó thì app trả lại timeout đèn nền; phím hoặc chạm kế tiếp bật lại."
        )
        idle_hint.setObjectName("DialogHint")
        idle_hint.setWordWrap(True)
        card_layout.addWidget(idle_hint)
        self.add_body_widget(card)

        cancel = self.add_footer_button("Hủy", ghost=True, icon_name="fa5s.times")
        save = self.add_footer_button("Lưu cài đặt", accent=True, icon_name="fa5s.save")
        cancel.clicked.connect(self.reject)
        save.clicked.connect(self.accept)
        self.keep_on.toggled.connect(self.idle_spin.setEnabled)
        self.idle_spin.setEnabled(self.keep_on.isChecked())

    @property
    def keep_screen_on(self) -> bool:
        return self.keep_on.isChecked()

    @property
    def idle_dim_seconds(self) -> int:
        return self.idle_spin.value()
