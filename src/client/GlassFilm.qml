import QtQuick
import "FleetUi"

// A thin surface on solid data panels. No extra framebuffer on the 2D path.
Rectangle {
    gradient:Gradient {
        GradientStop {position:0;color:Theme.filmTop}
        GradientStop {position:.64;color:"#00ffffff"}
        GradientStop {position:1;color:Theme.filmBottom}
    }
    border.color:Theme.filmEdge
}
