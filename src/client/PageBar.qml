import QtQuick
import "FleetUi"
Rectangle {
    id:bar
    property string title:""
    property string summary:""
    property Item actions
    property Item filters
    property int margin:width<=1440?16:24
    width:parent.width
    height:filters?130:64
    color:Theme.surface
    GlassFilm {anchors.fill:parent;border.width:0}
    Type {id:titleText;x:bar.margin;px:20;medium:true;text:bar.title;height:64}
    Type {x:titleText.x+titleText.width+16; width:Math.max(0,actionsHost.x-x-12);height:64; color:Theme.ink2;text:bar.summary}
    Item {
        id:actionsHost;x:bar.width-bar.margin-width;width:bar.actions?.implicitWidth||0; height:30;y:17
    }
    Flickable {
        id:filterHost
        x:bar.margin;y:62; width:bar.width-2*bar.margin; height:62
        clip:true;contentWidth:bar.filters?.implicitWidth||0;contentHeight:height
        boundsBehavior:Flickable.StopAtBounds
    }
    onActionsChanged:if(actions)actions.parent=actionsHost
    onFiltersChanged:if(filters)filters.parent=filterHost.contentItem
    Rectangle {y:parent.height-1;width:parent.width;height:1;color:Theme.line}
}
