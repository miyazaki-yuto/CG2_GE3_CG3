"""Generate original, redistributable FBX fixtures; no third-party artwork."""
from pathlib import Path

def fixture(skeletal=True, mesh=True, unit=100, root_x=0, texture=False, bones=1):
    size=100/unit
    verts=[(-.25,0,-.2),(.25,0,-.2),(.25,1.8,-.2),(-.25,1.8,-.2),(-.25,0,.2),(.25,0,.2),(.25,1.8,.2),(-.25,1.8,.2)]
    triangles=[(0,2,1),(0,3,2),(4,5,6),(4,6,7),(0,1,5),(0,5,4),(3,7,6),(3,6,2),(0,4,7),(0,7,3),(1,2,6),(1,6,5)]
    h='''; FBX 7.4.0 project file
; Original CG2 procedural test asset. CC0-1.0.
FBXHeaderExtension: {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
    Creator: "CG2 procedural fixture"
}
GlobalSettings: {
    Version: 1000
    Properties70: {
        P: "UpAxis", "int", "Integer", "",1
        P: "UpAxisSign", "int", "Integer", "",1
        P: "FrontAxis", "int", "Integer", "",2
        P: "FrontAxisSign", "int", "Integer", "",-1
        P: "CoordAxis", "int", "Integer", "",0
        P: "CoordAxisSign", "int", "Integer", "",1
        P: "UnitScaleFactor", "double", "Number", "",UNIT
        P: "OriginalUnitScaleFactor", "double", "Number", "",UNIT
        P: "TimeMode", "enum", "", "",6
    }
}
Objects: {
'''.replace('UNIT',str(unit))
    objects=[];connections=[]
    identity='1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1'
    if mesh:
        positions=','.join(str(v*size) for p in verts for v in p)
        faces=','.join(str(v) for a,b,c in triangles for v in (a,b,-c-1))
        uv=','.join('0,0,1,1,1,0' for _ in triangles)
        objects.append(f'''    Geometry: 1, "Geometry::Body", "Mesh" {{
        GeometryVersion: 124
        Vertices: *24 {{ a: {positions} }}
        PolygonVertexIndex: *36 {{ a: {faces} }}
        LayerElementUV: 0 {{
            Version: 101
            Name: "UVMap"
            MappingInformationType: "ByPolygonVertex"
            ReferenceInformationType: "Direct"
            UV: *72 {{ a: {uv} }}
        }}
        LayerElementMaterial: 0 {{
            Version: 101
            Name: ""
            MappingInformationType: "AllSame"
            ReferenceInformationType: "IndexToDirect"
            Materials: *1 {{ a: 0 }}
        }}
        Layer: 0 {{
            Version: 100
            LayerElement: {{ Type: "LayerElementUV" TypedIndex: 0 }}
            LayerElement: {{ Type: "LayerElementMaterial" TypedIndex: 0 }}
        }}
    }}
    Model: 2, "Model::Body", "Mesh" {{
        Version: 232
        Properties70: {{
            P: "Lcl Translation", "Lcl Translation", "", "A",0,0,0
            P: "Lcl Rotation", "Lcl Rotation", "", "A",0,0,0
            P: "Lcl Scaling", "Lcl Scaling", "", "A",1,1,1
        }}
        Shading: T
        Culling: "CullingOff"
    }}
    Material: 5, "Material::Body", "" {{
        Version: 102
        ShadingModel: "phong"
        MultiLayer: 0
        Properties70: {{
            P: "DiffuseColor", "Color", "", "A",0.45,0.12,0.12
        }}
    }}''')
        connections+=['C: "OO",1,2','C: "OO",2,0','C: "OO",5,2']
        if texture:
            objects.append('''    Texture: 6, "Texture::Body", "" {
        Type: "TextureVideoClip"
        Version: 202
        TextureName: "Texture::Body"
        Media: "Video::Body"
        FileName: "C:/OriginalArtist/Textures/Body.png"
        RelativeFilename: "Textures/Body.png"
        ModelUVTranslation: 0,0
        ModelUVScaling: 1,1
        Texture_Alpha_Source: "None"
        Cropping: 0,0,0,0
    }
    Video: 7, "Video::Body", "Clip" {
        Type: "Clip"
        Properties70: { P: "Path", "KString", "XRefUrl", "", "Textures/Body.png" }
        Filename: "C:/OriginalArtist/Textures/Body.png"
        RelativeFilename: "Textures/Body.png"
    }''')
            connections+=['C: "OP",6,5,"DiffuseColor"','C: "OO",7,6']
    if skeletal:
        if mesh:objects.append('''    Deformer: 10, "Deformer::Skin", "Skin" {
        Version: 101
        Link_DeformAcuracy: 50
    }''');connections+=['C: "OO",10,1'] if mesh else []
        for i in range(bones):
            bone=1000+i;cluster=2000+i
            objects.append(f'''    Model: {bone}, "Model::Bone{i}", "LimbNode" {{
        Version: 232
        Properties70: {{
            P: "Lcl Translation", "Lcl Translation", "", "A",{root_x*size},0,0
            P: "Lcl Rotation", "Lcl Rotation", "", "A",0,0,0
            P: "Lcl Scaling", "Lcl Scaling", "", "A",1,1,1
        }}
    }}''')
            connections.append(f'C: "OO",{bone},0')
            if mesh:
                weights=','.join(str(1/bones) for _ in range(8))
                objects.append(f'''    Deformer: {cluster}, "SubDeformer::Bone{i}", "Cluster" {{
        Version: 100
        UserData: "", ""
        Indexes: *8 {{ a: 0,1,2,3,4,5,6,7 }}
        Weights: *8 {{ a: {weights} }}
        Transform: *16 {{ a: {identity} }}
        TransformLink: *16 {{ a: {identity} }}
    }}''')
                connections+=[f'C: "OO",{cluster},10',f'C: "OO",{bone},{cluster}']
        for index,(name,values) in enumerate([('Idle',[0,3,0,-3,0]),('Walk',[0,12,0,-12,0]),('Attack',[0,0,35,-10,0])]):
            stack=3000+index*10;layer=stack+1;node=stack+2;curve=stack+3
            objects.append(f'''    AnimationStack: {stack}, "AnimStack::{name}", "" {{
        Properties70: {{
            P: "LocalStart", "KTime", "Time", "",0
            P: "LocalStop", "KTime", "Time", "",92372316000
            P: "ReferenceStart", "KTime", "Time", "",0
            P: "ReferenceStop", "KTime", "Time", "",92372316000
        }}
    }}
    AnimationLayer: {layer}, "AnimLayer::Base", "" {{ }}
    AnimationCurveNode: {node}, "AnimCurveNode::R", "" {{
        Properties70: {{
            P: "d|X", "Number", "", "A",0
            P: "d|Y", "Number", "", "A",0
            P: "d|Z", "Number", "", "A",0
        }}
    }}
    AnimationCurve: {curve}, "AnimCurve::Z", "" {{
        Default: 0
        KeyVer: 4008
        KeyTime: *5 {{ a: 0,23093079000,46186158000,69279237000,92372316000 }}
        KeyValueFloat: *5 {{ a: {','.join(map(str,values))} }}
        KeyAttrFlags: *1 {{ a: 24836 }}
        KeyAttrDataFloat: *4 {{ a: 0,0,0,0 }}
        KeyAttrRefCount: *1 {{ a: 5 }}
    }}''')
            connections += [f'C: "OO",{layer},{stack}',f'C: "OO",{node},{layer}',f'C: "OP",{node},1000,"Lcl Rotation"',f'C: "OP",{curve},{node},"d|Z"']
    return h+'\n'.join(objects)+'\n}\nConnections: {\n'+'\n'.join('    '+c for c in connections)+'\n}\n'

if __name__=='__main__':
    out=Path(__file__).parent
    out.mkdir(exist_ok=True)
    for name,options in {'Enemy':{},'Motion':{'mesh':False},'Mismatch':{'mesh':False,'root_x':1},'Centimeters':{'unit':1},'Weights':{'bones':5},'TooManyBones':{'bones':129},'Textured':{'texture':True},'Static':{'skeletal':False}}.items():
        (out/(name+'.fbx')).write_text(fixture(**options),encoding='utf-8')
    print('Created original FBX fixtures:',out)
