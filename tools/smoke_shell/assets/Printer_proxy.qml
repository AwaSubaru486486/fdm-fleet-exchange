import QtQuick
import QtQuick3D

Node {
    id: root
    objectName: "Root"

    // Resources
    PrincipledMaterial {
        id: defaultMaterial_material
        objectName: "DefaultMaterial"
        baseColor: "#ff999999"
        indexOfRefraction: 1
    }

    // Nodes:
    Node {
        id: printer_proxy_obj
        objectName: "printer_proxy.obj"
        Node {
            id: printer_proxy
            objectName: "printer_proxy"
        }
        Model {
            id: base
            objectName: "base"
            source: "meshes/base_mesh.mesh"
            materials: [
                defaultMaterial_material
            ]
        }
        Model {
            id: left_gantry
            objectName: "left_gantry"
            source: "meshes/left_gantry_mesh.mesh"
            materials: [
                defaultMaterial_material
            ]
        }
        Model {
            id: extruder
            objectName: "extruder"
            source: "meshes/extruder_mesh.mesh"
            materials: [
                defaultMaterial_material
            ]
        }
    }

    // Animations:
}
