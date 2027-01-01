import Cocoa
import FlutterMacOS

class MainFlutterWindow: NSWindow {
  override func awakeFromNib() {
    let flutterViewController = FlutterViewController()
    self.contentViewController = flutterViewController
    let available = (screen ?? NSScreen.main)?.visibleFrame.size ?? NSSize(width: 1280, height: 850)
    contentMinSize = NSSize(width: 360, height: 520)
    setContentSize(NSSize(width: min(1228, available.width * 0.94),
                          height: min(800, available.height * 0.90)))
    center()

    RegisterGeneratedPlugins(registry: flutterViewController)

    super.awakeFromNib()
  }
}
