//! The symbol in the menu bar and next to the clock: "ki" of the logo with its dot, and nothing behind it. The lines are white, and black
//! where the bar is light. The system could do that by itself, but only for symbols of one colour.
use tauri::image::Image;
use tauri::tray::TrayIcon;

pub fn white() -> Image<'static> {
    tauri::include_image!("icons/tray-white.png")
}

#[cfg(not(any(target_os = "macos", windows)))]
pub fn follow(_: &TrayIcon) {}

/// The system draws it anew for every bar: each screen has its own, and what is behind it decides.
#[cfg(target_os = "macos")]
pub fn follow(tray: &TrayIcon) {
    let _ = tray.with_inner_tray_icon(|tray| {
        let main = objc2::MainThreadMarker::new()?;
        tray.ns_status_item()?.button(main)?.setImage(Some(&mac::image()));
        Some(())
    });
}

#[cfg(target_os = "macos")]
mod mac {
    use block2::RcBlock;
    use objc2::rc::Retained;
    use objc2::runtime::Bool;
    use objc2_app_kit::{NSAppearance, NSBezierPath, NSColor, NSImage, NSImageCacheMode, NSLineCapStyle};
    use objc2_foundation::{NSPoint, NSRect, NSSize};

    /// The picture is as high as the others up there, the letters in it are lower. Like `tray` in icons/make.py.
    const HIGH: f64 = 18.0;
    const WIDE: f64 = 12.0;

    pub fn image() -> Retained<NSImage> {
        let draw = RcBlock::new(|_: NSRect| {
            let dark = NSAppearance::currentDrawingAppearance().name().to_string().contains("Dark");
            NSColor::colorWithSRGBRed_green_blue_alpha(1.0, 90.0 / 255.0, 54.0 / 255.0, 1.0).setFill();
            NSBezierPath::bezierPathWithOvalInRect(NSRect::new(NSPoint::new(8.5, 3.0), NSSize::new(3.0, 3.0))).fill();
            if dark { NSColor::whiteColor() } else { NSColor::blackColor() }.setStroke();
            let lines = NSBezierPath::bezierPath();
            lines.setLineWidth(2.0);
            lines.setLineCapStyle(NSLineCapStyle::Round);
            for (x0, y0, x1, y1) in [(1.5, 4.0, 1.5, 14.0), (5.7, 8.5, 1.7, 11.7), (3.1, 10.5, 6.2, 14.0), (10.0, 8.5, 10.0, 14.0)] {
                lines.moveToPoint(NSPoint::new(x0, y0));
                lines.lineToPoint(NSPoint::new(x1, y1));
            }
            lines.stroke();
            Bool::YES
        });
        let image = NSImage::imageWithSize_flipped_drawingHandler(NSSize::new(WIDE, HIGH), true, &draw);
        image.setCacheMode(NSImageCacheMode::Never); // or a white one could stay on a light bar
        image
    }

    #[cfg(test)]
    mod tests {
        use super::*;
        use objc2::AnyThread;
        use objc2_app_kit::{NSAppearanceNameAqua, NSAppearanceNameDarkAqua, NSBitmapImageRep, NSCalibratedRGBColorSpace, NSCompositingOperation, NSGraphicsContext};

        /// Red, green, blue and how solid it is, at one point of the picture.
        fn colors(name: &objc2_app_kit::NSAppearanceName, points: [(isize, isize); 4]) -> Vec<[u8; 4]> {
            let (w, h) = (WIDE as isize * 2, HIGH as isize * 2);
            let map = unsafe {
                NSBitmapImageRep::initWithBitmapDataPlanes_pixelsWide_pixelsHigh_bitsPerSample_samplesPerPixel_hasAlpha_isPlanar_colorSpaceName_bytesPerRow_bitsPerPixel(
                    NSBitmapImageRep::alloc(), std::ptr::null_mut(), w, h, 8, 4, true, false, NSCalibratedRGBColorSpace, 0, 0)
            }.unwrap();
            let context = NSGraphicsContext::graphicsContextWithBitmapImageRep(&map).unwrap();
            NSGraphicsContext::saveGraphicsState_class();
            NSGraphicsContext::setCurrentContext(Some(&context));
            let all = NSRect::new(NSPoint::new(0.0, 0.0), NSSize::new(w as f64, h as f64));
            let draw = RcBlock::new(move || image().drawInRect_fromRect_operation_fraction(all, NSRect::ZERO, NSCompositingOperation::SourceOver, 1.0));
            NSAppearance::appearanceNamed(name).unwrap().performAsCurrentDrawingAppearance(&draw);
            NSGraphicsContext::restoreGraphicsState_class();
            points.iter().map(|(x, y)| {
                let mut c = [0usize; 4];
                unsafe { map.getPixel_atX_y(std::ptr::NonNull::from(&mut c).cast(), *x, *y) };
                c.map(|v| v as u8)
            }).collect()
        }

        #[test]
        fn the_letters_are_seen_on_every_bar() {
            let at = [(20, 9), (20, 22), (3, 14), (12, 9)]; // the dot, the i, the k, between them
            let (dark, light) = unsafe { (colors(NSAppearanceNameDarkAqua, at), colors(NSAppearanceNameAqua, at)) };
            assert_eq!((&dark[1..3], &light[1..3]), (&[[255; 4]; 2][..], &[[0, 0, 0, 255]; 2][..]));
            assert_eq!((dark[3][3], light[3][3]), (0, 0), "nothing behind it");
            assert!(dark[0] == light[0] && dark[0][0] > 200 && dark[0][2] < 120, "{dark:?}");
        }
    }
}

/// Windows says what the taskbar looks like only in the registry, apart from the programs.
#[cfg(windows)]
pub fn follow(tray: &TrayIcon) {
    use windows::Win32::System::Registry::{HKEY, HKEY_CURRENT_USER, KEY_NOTIFY, REG_NOTIFY_CHANGE_LAST_SET, RRF_RT_REG_DWORD, RegGetValueW, RegNotifyChangeKeyValue, RegOpenKeyExW};
    use windows::core::w;
    const WHERE: windows::core::PCWSTR = w!(r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");
    let light = || {
        let (mut value, mut size) = (0u32, 4u32);
        let read = unsafe { RegGetValueW(HKEY_CURRENT_USER, WHERE, w!("SystemUsesLightTheme"), RRF_RT_REG_DWORD, None, Some((&raw mut value).cast()), Some(&mut size)) };
        read.is_ok() && value != 0
    };
    let tray = tray.clone();
    std::thread::spawn(move || {
        let mut key = HKEY::default();
        let known = unsafe { RegOpenKeyExW(HKEY_CURRENT_USER, WHERE, None, KEY_NOTIFY, &mut key) }.is_ok();
        loop {
            let _ = tray.set_icon(Some(if light() { tauri::include_image!("icons/tray-black.png") } else { white() }));
            // Waits until something changes there
            if !known || unsafe { RegNotifyChangeKeyValue(key, false, REG_NOTIFY_CHANGE_LAST_SET, None, false) }.is_err() {
                return;
            }
        }
    });
}
