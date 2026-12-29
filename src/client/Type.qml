import QtQuick
import "FleetUi"

Text {
    property int px: 14
    property bool medium: false
    property bool numeric: false
    color: Theme.ink1
    textFormat: Text.PlainText
    font.family: medium ? Theme.familyMedium : Theme.family
    font.pixelSize: px
    font.weight: medium ? Font.Medium : Font.Normal
    font.variableAxes: ({ wght: medium ? Theme.weightMedium : Theme.weightRegular, wdth: Theme.widthNormal })
    font.features: ({ tnum: 1 })
    font.hintingPreference: Font.PreferVerticalHinting
    verticalAlignment: Text.AlignVCenter
    elide: Text.ElideRight
    renderType:Text.QtRendering
    renderTypeQuality:Text.HighRenderTypeQuality
}
