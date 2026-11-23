#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/System.h"
#include "game/GrassField.h"
#include "logic/Project.h"
#include "platform/Window.h"
#include "renderer/Camera.h"
#include "renderer/MeshData.h"
#include "renderer/Renderer.h"
#include "renderer/TreeData.h"
#include "renderer/overlay/Overlay.h"
#include "scene/Scene.h"
#include "ui/Ui.h"
#include "world/Wind.h"
#include "world/World.h"

// Befehlszeile des Editors (EditorMain.cpp)
struct EditorOptions {
    int         maxFrames = 0;      // > 0: Testlauf, nach so vielen Frames beenden
    std::string screenshotPath;     // Testlauf: letztes Bild als BMP
    std::string openScene;          // --szene NAME: gleich öffnen
    std::string newScene;           // --neu eigen|seed: gleich eine neue Szene anlegen
    std::string script;             // --skript "...": Bearbeitungsschritte für Tests (siehe Editor::runScript)
    std::string project;            // --projekt NAME: dieses Projekt bearbeiten (sonst das Beispiel "Verteidigung")
    std::string workspace;          // --bereich szene|logik|vorlagen: damit beginnen
    std::optional<Camera> camera;   // --cam X Y Z GIER NEIGUNG
    float       hours = -1;         // --time
    bool        rebuildThumbnails = false; // --vorschau-neu: Vorschaubilder neu erstellen (sonst aus dem Speicher)
    bool        vsync = true;
};

// Szenen-Editor (best3dgame_editor): Karten bauen wie in Unreal/Unity – mit dem echten Renderer des Spiels.
//
// Fenster: oben die Werkzeugleiste (Neu, Öffnen, Speichern, Werkzeug, Uhrzeit), links der Szenenbaum, rechts der
// Inspektor des gewählten Objekts (bzw. des Pinsels), unten der Asset-Browser, in der Mitte die Szene.
// Bedienung im Viewport: rechte Maustaste halten = umsehen, dabei WASD/Q/E fliegen (Shift schneller, Mausrad
// ändert das Tempo); Mausrad sonst = vor/zurück. Links klicken wählt ein Objekt, Ziehen verschiebt es auf dem Boden.
// Asset im Browser anklicken, dann in die Szene klicken = setzen (Shift: mehrere hintereinander). Werkzeug
// "Gelände": links malen hebt/senkt/glättet/ebnet (eigene Karte). Entf löscht, Strg+D dupliziert, F holt die Kamera
// zum Objekt, Strg+S speichert, Esc bricht ab.
//
// Bereiche (Reiter oben links): "Szene" wie beschrieben; "Logik" = Regeln des Spielmodus als Graph aus Knoten, die man
// verbindet; "Vorlagen" = Assets mit Eigenschaften (z. B. ein Gegner mit so und so viel Leben). Beides gehört zum
// Projekt (logic/Project.h) und braucht keine offene Szene – siehe EditorLogic.cpp.
//
// Leistung: das Gelände wird nach dem Malen ganz neu hochgeladen (~1 Mio. Gitterpunkte, gedrosselt auf höchstens
// alle 0,3 s) – später nur den bemalten Ausschnitt. Bäume: nur die Aufstellungen ändern sich, die Modelle bleiben.
class Editor {
public:
    int run(const EditorOptions& options);

private:
    enum class Tool { Select, Sculpt };
    enum class Brush { Raise, Lower, Smooth, Flatten };

    // --- Szene ---
    void newCustomScene(const std::string& name, float halfSize);
    void newSeedScene(const std::string& name, uint32_t seed, const WorldSettings& settings);
    // adoptProject: gehört die Szene als Karte zu einem anderen Projekt, dieses gleich mitladen (adoptProjectFor)
    bool openScene(const std::string& name, bool adoptProject = true);
    void saveScene();
    void playScene();               // speichern und im Spiel starten (F5)
    void loadSceneWorld();          // Welt, Gelände, Bäume, Gras für scene_ aufbauen und hochladen
    void uploadTerrain();           // Gelände neu hochladen (nach dem Malen)
    void uploadTrees();             // Bäume der Welt + gesetzte Bäume
    void markChanged(bool trees);   // Szene geändert (Bäume: neu aufstellen)

    // --- Frame ---
    void updateCamera(float dt);
    void updateViewport(float dt);
    void sculpt(const Vec3& at, float dt);
    void buildSceneMeshes();        // Objekte ohne eigenen Renderer, Markierungen, Fackeln
    void drawToolbar();
    void drawSceneTree();
    void drawInspector();
    void drawAssets();
    void drawStartPage();
    // labelWidth: Breite der Beschriftung in Einheiten der Oberfläche
    bool numberField(const char* label, float& value, float x, float y, float w, float h, float labelWidth = 70);

    // --- Viewport ---
    bool     overViewport() const;
    bool     cursorRay(Vec3& origin, Vec3& dir) const;
    bool     groundUnderCursor(Vec3& out) const;  // Gelände oder ein Block der Szene (der nähere Treffer)
    bool     terrainUnderCursor(Vec3& out, float& distance) const;
    uint32_t pickEntity() const;
    // templateName: Vorlage eines Gegners (Asset "gegner")
    void     placeAsset(const std::string& key, const Vec3& ground, const std::string& templateName = {});
    // Gegnerarten des Projekts fürs Zeichnen in der Szene (mit den Indizes ihrer geladenen Modelle)
    std::vector<MonsterDef> sceneEnemyDefs() const;
    void     drawTemplateIcon(float x, float y, float size, const MonsterStyle& style); // Karte im Asset-Browser
    void     focusSelected();
    void     runScript(int frame);

    // --- Vorschaubilder der Assets: beim Start jedes Asset einzeln auf einer kleinen Karte mit dem echten Renderer
    // abbilden (ein paar Frames je Asset, dann Bild holen), verkleinert in den Bild-Atlas der Oberfläche ---
    static constexpr int kThumbSize = 128; // Pixel je Vorschaubild im Atlas
    static constexpr int kThumbFrames = 5; // Frames je Asset (Schatten, Wolken und Licht stellen sich ein)
    void stageThumbnail(int asset);        // Asset aufstellen, Kamera davor
    void storeThumbnail(int asset, const std::vector<uint32_t>& rgba, uint32_t w, uint32_t h);
    bool thumbnails() const { return thumbAsset_ >= 0; } // werden gerade erstellt
    // Zwischenspeicher userDataDir()/editor/vorschau.bin: gilt, solange der Schlüssel passt (Katalog und
    // kThumbVersion – nach geänderten Modellen erhöhen, oder --vorschau-neu)
    static constexpr uint32_t kThumbVersion = 1;
    uint64_t thumbKey() const;
    bool     loadThumbnails();
    void     saveThumbnails() const;
    void     drawThumbnailProgress();
    int                   thumbAsset_ = -1, thumbFrame_ = 0;
    std::vector<uint32_t> thumbAtlas_;
    std::vector<bool>     hasThumb_;       // je Asset (Index in assetCatalog)

    // --- Gizmo am gewählten Objekt (EditorGizmo.cpp), im Bildraum über der Szene gezeichnet (immer sichtbar, gleich
    // groß in jeder Entfernung): Verschieben (Pfeile x/y/z, Quadrat in der Mitte = frei auf dem Boden), Drehen (Ring um
    // die Hochachse), Skalieren (gleichmäßig, Würfel an den Achsen). W/E/R wechseln, Shift rastet ein (1 m, 15°, 0,1).
    enum class GizmoMode { Move, Rotate, Scale };
    enum class Handle { None, X, Y, Z, Ground, Ring, Scale };
    struct GizmoFrame {          // Lage des Gizmos in diesem Frame
        bool  valid = false;
        Vec3  pivot;             // Fußpunkt des Objekts (Welt)
        float length = 1;        // m: Achslänge, die auf dem Bild kGizmoPixels lang ist
        float cx = 0, cy = 0;    // Pivot auf dem Bildschirm (Pixel)
    };
    GizmoFrame gizmoFrame() const;
    bool       project(const Vec3& p, float& x, float& y) const; // Welt -> Pixel im Fenster (false: hinter der Kamera)
    Handle     gizmoHandleAt(const GizmoFrame& g) const;          // Griff unter der Maus
    void       beginGizmoDrag(Handle handle);
    void       updateGizmoDrag();                                  // während die Maus gedrückt ist
    void       drawGizmo();
    GizmoMode  gizmoMode_ = GizmoMode::Move;
    Handle     gizmoHot_ = Handle::None, gizmoDrag_ = Handle::None;
    // Zustand beim Greifen: Weltlage, Höhe über dem Boden, Drehung (Grad), Größe; Griffwert (Achsparameter in m,
    // Winkel in Bogenmaß bzw. Mausabstand in Pixeln) und Versatz Boden -> Fußpunkt beim freien Verschieben
    Vec3       grabPos_, grabOffset_;
    float      grabHeight_ = 0, grabYaw_ = 0, grabScale_ = 1, grabValue_ = 0;
    void       buildDragMotions();    // gezogene Bäume für diesen Frame an die neue Stelle (TreeMotion::placed)
    std::vector<TreeMotion> treeMotions_;
    bool       treesPending_ = false; // Regler im Inspektor gezogen: Bäume beim Loslassen hochladen

    // --- Projekt: visuelle Logik und Vorlagen (EditorLogic.cpp) ---
    enum class Workspace { Scene, Logic, Templates };
    enum class LogicDrag { None, Pan, Node, Link };
    struct LogicPin { // ein Anschluss eines Knotens
        uint32_t node = 0;
        uint8_t  pin = 0;
        bool     exec = false, output = false;
        bool     valid() const { return node != 0; }
    };
    void loadProject(const std::string& name);
    // Alle Projekte zur Wahl: die eingebauten Beispiele und die im Ordner des Nutzers
    std::vector<std::string> projectNames() const;
    // Ist die Szene die Karte eines anderen Projekts, dieses laden – dann spielt "Spielen (F5)" sie mit dessen Regeln
    // und Spielart (z. B. das Level des Beispiels "Sprunglauf" in Seitenansicht). Nicht bei ungespeichertem Projekt
    void adoptProjectFor(const std::string& sceneName);
    std::vector<std::string> projectChoices_; // für die Wahl in der Werkzeugleiste (alle paar Sekunden neu)
    double                   projectChoicesAt_ = -100;
    void saveProject();
    void playProject();          // speichern und im Spiel ausprobieren (F5): Testwelt mit diesem Projekt
    void compileProject();       // übersetzen wie das Spiel: Fehler für die Anzeige
    void projectChanged();       // ungespeichert + neu übersetzen
    void renameReferences(PinType type, const std::string& before, const std::string& after);
    void logProjectSummary() const;
    bool runProjectScript(const std::string& step);
    void drawLogicWorkspace();
    void drawLogicCanvas(float x0, float y0, float x1, float y1);
    void drawLogicPalette(float x, float y, float w, float h);
    void drawLogicInspector(float x, float y, float w, float h);
    void drawLogicStatus(float x, float y, float w, float h);
    void drawTemplatesWorkspace();
    void addLogicNode(const NodeDef& def);
    void duplicateLogicNode();
    Workspace               workspace_ = Workspace::Scene;
    Project                 project_;
    bool                    projectDirty_ = false; // ungespeichert
    std::vector<std::string> mapChoices_;          // Szenen zur Wahl als Karte des Projekts (alle paar Sekunden neu)
    double                  mapChoicesAt_ = -100;
    LogicProgram            logicProgram_;         // letzte Übersetzung (Größe für die Anzeige)
    std::vector<LogicError> logicErrors_;
    uint32_t                logicSelected_ = 0;    // gewählter Knoten
    int                     variableSelected_ = -1, templateSelected_ = 0;
    float                   logicX_ = 0, logicY_ = 0; // linke obere Ecke des Ausschnitts (Einheiten der Arbeitsfläche)
    int                     logicZoom_ = 3;        // Stufe des Maßstabs
    LogicDrag               logicDrag_ = LogicDrag::None;
    LogicPin                linkFrom_;             // Verbindung, die gerade gezogen wird
    float                   logicMouseX_ = 0, logicMouseY_ = 0;
    std::string             nodeSearch_, newProperty_;
    bool                    sideRulesOpen_ = false; // Inspektor der Logik zeigt die Regeln der Spielart Seitenansicht
    // Vorschau der gewählten Vorlage (Bereich "Vorlagen"): das Modell mit ihrem Aussehen vor einfarbigem Grund,
    // gezeichnet vom echten Renderer in diesem Ausschnitt des Fensters (Pixel; Breite 0 = keine)
    MeshData                previewMesh_;
    std::vector<ModelInstance> previewModels_;     // hat die Vorlage ein eigenes Modell: dieses statt previewMesh_
    // Eigene Modelle der Vorlagen (Ordner "modelle" des Projekts): geladene Dateien in der Reihenfolge ihrer
    // Indizes ab ModelId::Count, und die Dateien zur Wahl (alle paar Sekunden neu gelesen)
    std::vector<std::string> projectModelFiles_;
    std::vector<std::string> modelChoices_;
    double                  modelChoicesAt_ = -100;
    void reloadProjectModels(bool force = false);  // nach Änderungen an "Modell": Dateien laden und hochladen
    int  projectModelIndex(const std::string& file) const; // Index fürs Zeichnen, -1 = nicht geladen
    Camera                  previewCamera_;
    float                   previewX_ = 0, previewY_ = 0, previewW_ = 0, previewH_ = 0;
    float                   paletteScroll_ = 0;

    float s() const; // Maßstab der Oberfläche
    float viewLeft() const, viewRight() const, viewTop() const, viewBottom() const;

    // --- Leisten: links (Szenenbaum), rechts (Inspektor) und unten (Assets) an ihrer Kante mit der Maus größer
    // oder kleiner ziehen. Maße in Einheiten der Oberfläche, gespeichert in userDataDir()/editor/leisten.txt (dort
    // auch, ob das Fenster maximiert war und auf welchem Monitor – beim Beenden geschrieben, beim Start übernommen) ---
    enum class Split { None, Left, Right, Bottom };
    void  updateSplitters();        // Ziehen an den Kanten (vor dem Viewport: der Klick gehört dann der Kante)
    void  clampPanels();            // Maße so begrenzen, dass Leisten und Szene ins Fenster passen
    void  drawSplitters();          // Kante unter der Maus bzw. beim Ziehen hervorheben
    Split splitterAt(float x, float y) const;
    void  loadPanels();
    void  savePanels() const;
    float leftW_ = 230, rightW_ = 270, bottomH_ = 132;
    bool        startMaximized_ = false; // aus leisten.txt: so öffnet das Fenster
    std::string startMonitor_;
    Split splitHot_ = Split::None, splitDrag_ = Split::None;
    float splitGrab_ = 0;           // Abstand der Maus zur Kante beim Greifen (Pixel)

    EditorOptions options_;
    Window        window_;
    Renderer      renderer_;
    Overlay       overlay_;
    Ui            ui_;
    WindModel     wind_;
    GrassField    grass_;
    std::unique_ptr<World> world_;
    std::optional<Scene>   scene_;
    TreeData      treeData_;      // Modelle einmal je Seed, Aufstellungen je Änderung
    uint32_t      treeSeed_ = 0;
    bool          hasTreeData_ = false;
    bool          treeModelsUploaded_ = false; // Renderer hat die Modelle von treeData_ (danach nur Aufstellungen)

    Camera        camera_;
    float         flySpeed_ = 15.0f; // m/s
    bool          looking_ = false;  // rechte Maustaste gehalten
    double        time_ = 0;

    Tool          tool_ = Tool::Select;
    Brush         brush_ = Brush::Raise;
    float         brushRadius_ = 8.0f, brushStrength_ = 3.0f; // m, m/s
    float         flattenHeight_ = 0;
    bool          terrainDirty_ = false;
    double        lastTerrainUpload_ = 0;

    uint32_t      selected_ = 0;
    std::string   placing_;          // Asset, das beim nächsten Klick gesetzt wird
    std::string   placingTemplate_;  // ... bei einem Gegner (Asset "gegner"): seine Vorlage
    bool          changed_ = false;  // ungespeichert
    std::string   status_;           // Meldung in der Werkzeugleiste
    ChildProcess  playProcess_;      // gestartetes Spiel (Spielen, F5)
    double        statusUntil_ = 0;
    std::string   assetCategory_ = "Bäume";
    float         treeScroll_ = 0;
    float         assetScroll_ = 0; // Asset-Browser: Karten in Zeilen, Mausrad scrollt

    // Inspektor: Zahl, die gerade getippt wird
    std::string   editLabel_, editText_;

    // Startseite (neue Szene)
    std::string   newName_ = "Neue Szene";
    int           newMode_ = 0;      // 0 = eigene Karte, 1 = Seed
    int           newSize_ = 1;      // Index in kMapSizes
    std::string   newSeed_ = "1337";
    WorldSettings newSettings_;
    std::vector<std::string> sceneList_;

    MeshData                      meshes_;
    std::vector<ModelInstance>    models_;
    std::vector<PointLight>       lights_;
    std::vector<ParticleInstance> particles_;
    std::vector<std::string>      scriptSteps_;
};
