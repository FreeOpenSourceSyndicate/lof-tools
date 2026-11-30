#include "gui/character_editor_panel.h"

#include "core/character_revive.h"

#include <algorithm>

#include <QBrush>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "core/tables.h"
#include "gui/flow_layout.h"

namespace loftools {

namespace {

constexpr int kStatMax = 255;
constexpr int kSkillMax = 100;

// A QStackedWidget whose height follows the current page's height-for-width, so
// the flow layout inside a page can grow vertically when its groups wrap.
class FormStack : public QStackedWidget {
public:
    using QStackedWidget::QStackedWidget;

    bool hasHeightForWidth() const override {
        return currentWidget() && currentWidget()->hasHeightForWidth();
    }
    int heightForWidth(int w) const override {
        return currentWidget() ? currentWidget()->heightForWidth(w) : -1;
    }
    QSize sizeHint() const override {
        return currentWidget() ? currentWidget()->sizeHint()
                               : QStackedWidget::sizeHint();
    }
    QSize minimumSizeHint() const override {
        return currentWidget() ? currentWidget()->minimumSizeHint()
                               : QStackedWidget::minimumSizeHint();
    }
};

QSpinBox* make_spin(int lo, int hi, QWidget* parent) {
    auto* s = new QSpinBox(parent);
    s->setRange(lo, hi);
    return s;
}

void fill_item_combo(QComboBox* box) {
    box->addItem(QObject::tr("(empty)"), 0);
    for (size_t i = 0; i < kItemCount; ++i)
        box->addItem(QString::fromLatin1(kItems[i].name), (int)(i + 1));
}

void fill_spell_combo(QComboBox* box) {
    box->addItem(QObject::tr("(empty)"), 0);
    for (size_t i = 0; i < kSpellCount; ++i)
        box->addItem(QString::fromLatin1(kSpellNames[i]), (int)(i + 1));
}

// Selecting a value that is not in the table would silently rewrite it as
// "(empty)", so unknown ids get an extra entry that round-trips verbatim.
int combo_index_for_value(QComboBox* box, int value) {
    const int idx = box->findData(value);
    if (idx >= 0) return idx;
    box->addItem(QObject::tr("(unknown id %1)").arg(value), value);
    return box->count() - 1;
}

}  // namespace

// ---------------------------------------------------------------------------
// CharacterForm
// ---------------------------------------------------------------------------

CharacterForm::CharacterForm(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);

    // The small field groups flow into as many rows as the width allows; the
    // flow layout only overflows (and so shows a horizontal scrollbar) when a
    // single group cannot fit on a row of its own.
    auto* flow_host = new QWidget(this);
    auto* flow = new FlowLayout(flow_host, 0, 8, 8);

    auto* identity = new QGroupBox(tr("Identity"), this);
    auto* id_form = new QFormLayout(identity);
    name_ = new QLineEdit(this);
    name_->setMaxLength(13);
    level_ = make_spin(0, 255, this);
    sex_ = new QComboBox(this);
    for (uint8_t i = 0; i < kSexCount; ++i) sex_->addItem(sex_name(i), i);
    race_ = new QComboBox(this);
    for (uint8_t i = 0; i < kRaceCount; ++i) race_->addItem(race_name(i), i);
    profession_ = new QComboBox(this);
    // Offer the NPC value too, not just 0..11.  A roster may legitimately hold
    // it, and a combo with no such item would silently rewrite it on the next
    // save of any unrelated field.
    for (uint8_t i = 0; i < kProfessionChoiceCount; ++i)
        profession_->addItem(profession_choice_name(i), i);
    alignment_ = new QComboBox(this);
    for (uint8_t i = 0; i < kAlignmentCount; ++i)
        alignment_->addItem(alignment_name(i), i);
    id_form->addRow(tr("Name"), name_);
    id_form->addRow(tr("Rank (level)"), level_);
    id_form->addRow(tr("Sex"), sex_);
    id_form->addRow(tr("Race"), race_);
    id_form->addRow(tr("Profession"), profession_);
    id_form->addRow(tr("Alignment"), alignment_);
    flow->addWidget(identity);

    auto* attrs = new QGroupBox(tr("Attributes"), this);
    auto* attr_form = new QFormLayout(attrs);
    str_ = make_spin(0, kStatMax, this);
    con_ = make_spin(0, kStatMax, this);
    dex_ = make_spin(0, kStatMax, this);
    intel_ = make_spin(0, kStatMax, this);
    wis_ = make_spin(0, kStatMax, this);
    attr_form->addRow(tr("Strength"), str_);
    attr_form->addRow(tr("Constitution"), con_);
    attr_form->addRow(tr("Dexterity"), dex_);
    attr_form->addRow(tr("Intelligence"), intel_);
    attr_form->addRow(tr("Wisdom"), wis_);
    flow->addWidget(attrs);

    auto* vitals = new QGroupBox(tr("Vitals"), this);
    auto* vit_form = new QFormLayout(vitals);
    hp_cur_ = make_spin(0, 65535, this);
    hp_max_ = make_spin(0, 65535, this);
    mp_cur_ = make_spin(0, 255, this);
    mp_max_ = make_spin(0, 255, this);
    spell_count_ = make_spin(0, (int)char_off::kSpellSlots, this);
    vit_form->addRow(tr("Hit points (current)"), hp_cur_);
    vit_form->addRow(tr("Hit points (max)"), hp_max_);
    vit_form->addRow(tr("Magic points (current)"), mp_cur_);
    vit_form->addRow(tr("Magic points (max)"), mp_max_);
    vit_form->addRow(tr("Spells known (count)"), spell_count_);
    flow->addWidget(vitals);

    // Condition / revivability.  A dead character is a normal game state, so it
    // is shown here rather than in the sanitizer; the button only helps when the
    // corpse is one the temple will no longer raise.
    auto* cond = new QGroupBox(tr("Condition"), this);
    auto* cond_form = new QFormLayout(cond);
    status_ = new QComboBox(cond);
    for (uint8_t i = 0; i < kStatusCount; ++i)
        status_->addItem(QString::fromLatin1(status_long_name(i)), (int)i);
    cond_form->addRow(tr("Status"), status_);
    revive_note_ = new QLabel(cond);
    revive_note_->setWordWrap(true);
    cond_form->addRow(revive_note_);
    restore_ = new QPushButton(tr("Restore revivability"), cond);
    restore_->setToolTip(tr("The temple refuses a corpse whose max HP is 0. A "
                            "failed revive zeroes max HP and the game never "
                            "restores it, so this sets a plausible value "
                            "estimated from the character's level. The character "
                            "stays dead and can then be revived normally."));
    cond_form->addRow(restore_);
    flow->addWidget(cond);

    auto* money = new QGroupBox(tr("Money && Progress"), this);
    auto* money_form = new QFormLayout(money);
    exp_ = make_spin(-2147483647, 2147483647, this);
    gold_ = make_spin(0, 2147483647, this);
    deposit_ = make_spin(0, 2147483647, this);
    rations_ = make_spin(0, 255, this);
    money_form->addRow(tr("Experience"), exp_);
    money_form->addRow(tr("Gold (purse)"), gold_);
    money_form->addRow(tr("Gold (deposit)"), deposit_);
    money_form->addRow(tr("Rations"), rations_);
    flow->addWidget(money);

    auto* skills = new QGroupBox(tr("Skills (%)"), this);
    auto* skill_grid = new QGridLayout(skills);
    for (size_t i = 0; i < kSkillCount; ++i) {
        skill_grid->addWidget(new QLabel(QString::fromLatin1(skill_name(i)), this),
                              (int)i, 0);
        auto* spin = make_spin(0, kSkillMax, this);
        skills_.push_back(spin);
        skill_grid->addWidget(spin, (int)i, 1);
    }
    flow->addWidget(skills);

    auto* langs = new QGroupBox(tr("Languages"), this);
    auto* lang_grid = new QGridLayout(langs);
    for (size_t i = 0; i < kLanguageCount; ++i) {
        auto* cb = new QCheckBox(QString::fromLatin1(language_name(i)), this);
        languages_.push_back(cb);
        lang_grid->addWidget(cb, (int)i, 0);
    }
    flow->addWidget(langs);

    inventory_ = new QTableWidget(char_off::kInventorySlots, 5, this);
    inventory_->setHorizontalHeaderLabels(
        {tr("#"), tr("Item"), tr("Equipped"), tr("Condition %"), tr("Charges")});
    inventory_->verticalHeader()->setVisible(false);
    inventory_->setSelectionMode(QAbstractItemView::NoSelection);
    for (size_t s = 0; s < char_off::kInventorySlots; ++s) {
        auto* num = new QTableWidgetItem(QString::number(s + 1));
        num->setFlags(Qt::ItemIsEnabled);
        inventory_->setItem((int)s, 0, num);

        auto* combo = new QComboBox(inventory_);
        fill_item_combo(combo);
        inventory_->setCellWidget((int)s, 1, combo);

        auto* eq = new QTableWidgetItem();
        eq->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
        eq->setCheckState(Qt::Unchecked);
        inventory_->setItem((int)s, 2, eq);

        inventory_->setCellWidget((int)s, 3, make_spin(0, kSkillMax, inventory_));
        inventory_->setCellWidget((int)s, 4, make_spin(0, 255, inventory_));
    }
    inventory_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    inventory_->setMinimumHeight(180);

    // The small field groups flow above the wide tables, which stay full width.
    root->addWidget(flow_host);
    root->addWidget(inventory_, 1);

    spells_ = new QTableWidget(char_off::kSpellSlots, 3, this);
    spells_->setHorizontalHeaderLabels({tr("#"), tr("Spell"), tr("Casts")});
    spells_->verticalHeader()->setVisible(false);
    spells_->setSelectionMode(QAbstractItemView::NoSelection);
    for (size_t s = 0; s < char_off::kSpellSlots; ++s) {
        auto* num = new QTableWidgetItem(QString::number(s + 1));
        num->setFlags(Qt::ItemIsEnabled);
        spells_->setItem((int)s, 0, num);
        auto* combo = new QComboBox(spells_);
        fill_spell_combo(combo);
        spells_->setCellWidget((int)s, 1, combo);
        spells_->setCellWidget((int)s, 2, make_spin(0, 255, spells_));
    }
    spells_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    spells_->setMaximumHeight(170);
    root->addWidget(spells_);

    nsc_note_ = new QLabel(this);
    nsc_note_->setWordWrap(true);
    nsc_note_->setTextFormat(Qt::RichText);
    nsc_note_->setVisible(false);
    root->addWidget(nsc_note_);

    derived_ = new QLabel(this);
    derived_->setWordWrap(true);
    derived_->setTextFormat(Qt::RichText);
    root->addWidget(derived_);

    for (QSpinBox* s : skills_)
        connect(s, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    for (QCheckBox* c : languages_)
        connect(c, &QCheckBox::toggled, this, &CharacterForm::on_any_change);
    connect(name_, &QLineEdit::textChanged, this, &CharacterForm::on_any_change);
    connect(level_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(str_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(con_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(dex_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(intel_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(wis_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(hp_cur_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(hp_max_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(status_, &QComboBox::currentIndexChanged, this,
            &CharacterForm::on_any_change);
    connect(restore_, &QPushButton::clicked, this,
            &CharacterForm::on_restore_revivability);
    connect(mp_cur_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(mp_max_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(spell_count_, &QSpinBox::valueChanged, this,
            &CharacterForm::on_any_change);
    connect(exp_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(gold_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(deposit_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(rations_, &QSpinBox::valueChanged, this, &CharacterForm::on_any_change);
    connect(sex_, &QComboBox::currentIndexChanged, this, &CharacterForm::on_any_change);
    connect(race_, &QComboBox::currentIndexChanged, this, &CharacterForm::on_any_change);
    connect(profession_, &QComboBox::currentIndexChanged, this,
            &CharacterForm::on_any_change);
    connect(alignment_, &QComboBox::currentIndexChanged, this,
            &CharacterForm::on_any_change);
}

void CharacterForm::on_any_change() {
    update_revive_note();
    update_nsc_note();
    if (!loading_) emit changed();
}

// Keep the condition note and the restore button in step with the widgets, so
// they follow edits before they are written back to the character.
void CharacterForm::update_revive_note() {
    const bool dead = status_->currentData().toInt() == (int)kStatusDead;
    const bool blocked = dead && hp_max_->value() == 0;

    if (!dead) {
        revive_note_->setText(tr("Alive."));
        revive_note_->setStyleSheet(QString());
    } else if (!blocked) {
        revive_note_->setText(tr("Dead. The temple can still revive this "
                                 "character."));
        revive_note_->setStyleSheet(QString());
    } else {
        revive_note_->setText(tr("Dead with max HP 0: the temple will refuse to "
                                 "revive this character. A failed revive zeroes "
                                 "max HP and the game never restores it."));
        revive_note_->setStyleSheet("color: #b35c00;");
    }
    restore_->setEnabled(blocked);
}

void CharacterForm::on_restore_revivability() {
    // Estimate from the level rather than from the current max HP, which is the
    // destroyed value.  The character stays dead; this only makes it revivable.
    Character probe;
    probe.set_present(true);
    probe.set_level((uint8_t)level_->value());
    hp_max_->setValue(estimate_hp_max(probe));
    update_revive_note();
}

void CharacterForm::load(const Character& c) {
    loading_ = true;
    name_->setText(QString::fromLatin1(c.name().c_str()));
    level_->setValue(c.level());
    sex_->setCurrentIndex(combo_index_for_value(sex_, c.sex()));
    race_->setCurrentIndex(combo_index_for_value(race_, c.race()));
    profession_->setCurrentIndex(combo_index_for_value(profession_, c.profession()));
    alignment_->setCurrentIndex(combo_index_for_value(alignment_, c.alignment()));

    str_->setValue(c.str());
    con_->setValue(c.con());
    dex_->setValue(c.dex());
    intel_->setValue(c.intel());
    wis_->setValue(c.wis());

    hp_cur_->setValue(c.hp_cur());
    hp_max_->setValue(c.hp_max());
    status_->setCurrentIndex(status_->findData((int)c.status()));
    update_revive_note();
    mp_cur_->setValue(c.mp_cur());
    mp_max_->setValue(c.mp_max());
    spell_count_->setValue(c.spell_count());

    exp_->setValue(c.experience());
    gold_->setValue((int)std::min<uint32_t>(c.gold(), 2147483647u));
    deposit_->setValue((int)std::min<uint32_t>(c.deposit(), 2147483647u));
    rations_->setValue(c.rations());

    for (size_t i = 0; i < skills_.size(); ++i) skills_[i]->setValue(c.skill(i));
    for (size_t i = 0; i < languages_.size(); ++i)
        languages_[i]->setChecked(c.knows_language(i));

    for (size_t s = 0; s < char_off::kInventorySlots; ++s) {
        InvSlot slot = c.inventory(s);
        auto* combo = qobject_cast<QComboBox*>(inventory_->cellWidget((int)s, 1));
        combo->setCurrentIndex(combo_index_for_value(combo, slot.item));
        inventory_->item((int)s, 2)->setCheckState(slot.equipped ? Qt::Checked
                                                                 : Qt::Unchecked);
        qobject_cast<QSpinBox*>(inventory_->cellWidget((int)s, 3))
            ->setValue(slot.condition);
        qobject_cast<QSpinBox*>(inventory_->cellWidget((int)s, 4))
            ->setValue(slot.charges);
    }

    for (size_t s = 0; s < char_off::kSpellSlots; ++s) {
        SpellSlot sp = c.spell(s);
        auto* combo = qobject_cast<QComboBox*>(spells_->cellWidget((int)s, 1));
        combo->setCurrentIndex(combo_index_for_value(combo, sp.id));
        qobject_cast<QSpinBox*>(spells_->cellWidget((int)s, 2))->setValue(sp.casts);
        // The engine lists the first `spell_count` slots, even when a slot's id
        // was zeroed after its last cast was spent, so mark those explicitly.
        QTableWidgetItem* num = spells_->item((int)s, 0);
        const bool counted_blank = s < c.spell_count() && sp.id == 0;
        num->setText(counted_blank ? tr("%1 (spent)").arg(s + 1)
                                   : QString::number(s + 1));
        num->setForeground(counted_blank ? QBrush(QColor(0xb0, 0x50, 0x00))
                                         : QBrush());
    }

    derived_->setText(
        tr("<b>Read-only (recomputed by the engine):</b> defence %1, "
           "weight %2/%3 (shown /10), inventory slots used %4. "
           "<b>Tamper flag:</b> %5")
            .arg(c.defence())
            .arg(c.weight_cur())
            .arg(c.weight_max())
            .arg(c.inv_used())
            .arg(c.tampered() ? tr("SET (0xFC) - will be cleared on save")
                              : tr("clear")));
    update_nsc_note();
    baseline_ = c;
    loading_ = false;
}

// A member whose profession byte is 12 is an NPC: it came from the slot-fill
// path that copies a class template (asm 0x1DAAB writes the constant), not from
// character generation.  The profession name table has 12 entries, so the game
// prints two "?" glyphs in that field, and the member's stat block stays zeroed,
// which the sheet renders as "??".  Say only what is established.
void CharacterForm::update_nsc_note() {
    const bool nsc = profession_->currentData().toInt() == (int)kNscProfession;
    nsc_note_->setVisible(nsc);
    if (!nsc) return;
    nsc_note_->setText(
        tr("<b>NPC (profession 12).</b> The game's profession table has 12 "
           "entries (0-11), so it draws \"??\" in this field. This value is "
           "written by the routine that fills a slot from a class template (asm "
           "0x1DAAB), and such a member keeps a zeroed stat block. It is a "
           "normal state, not corruption, so the sanitiser leaves it alone. "
           "Choosing a real profession here turns it into an ordinary "
           "character."));
    nsc_note_->setStyleSheet("color: #7a4a00;");
}

void CharacterForm::apply(Character& c) const {
    // Apply the widgets to a copy of the record as it was loaded, then copy
    // back only the bytes that actually differ.  Fields the user never touched
    // therefore keep the file's original bytes -- including bytes this form
    // does not model and bytes whose meaning is still unknown.
    Character edited = baseline_;
    edited.set_name(name_->text().toLatin1().constData());
    edited.set_level((uint8_t)level_->value());
    edited.set_sex((uint8_t)sex_->currentData().toInt());
    edited.set_race((uint8_t)race_->currentData().toInt());
    edited.set_profession((uint8_t)profession_->currentData().toInt());
    edited.set_alignment((uint8_t)alignment_->currentData().toInt());

    edited.set_str((uint8_t)str_->value());
    edited.set_con((uint8_t)con_->value());
    edited.set_dex((uint8_t)dex_->value());
    edited.set_intel((uint8_t)intel_->value());
    edited.set_wis((uint8_t)wis_->value());

    edited.set_hp_cur((uint16_t)hp_cur_->value());
    edited.set_hp_max((uint16_t)hp_max_->value());
    edited.set_status((uint8_t)status_->currentData().toInt());
    edited.set_mp_cur((uint8_t)mp_cur_->value());
    edited.set_mp_max((uint8_t)mp_max_->value());

    edited.set_experience(exp_->value());
    edited.set_gold((uint32_t)gold_->value());
    edited.set_deposit((uint32_t)deposit_->value());
    edited.set_rations((uint8_t)rations_->value());

    for (size_t i = 0; i < skills_.size(); ++i)
        edited.set_skill(i, (uint8_t)skills_[i]->value());
    for (size_t i = 0; i < languages_.size(); ++i)
        edited.set_language(i, languages_[i]->isChecked());

    for (size_t s = 0; s < char_off::kInventorySlots; ++s) {
        InvSlot slot;
        auto* combo = qobject_cast<QComboBox*>(inventory_->cellWidget((int)s, 1));
        slot.item = (uint8_t)combo->currentData().toInt();
        slot.equipped =
            inventory_->item((int)s, 2)->checkState() == Qt::Checked ? 1 : 0;
        slot.condition =
            (uint8_t)qobject_cast<QSpinBox*>(inventory_->cellWidget((int)s, 3))
                ->value();
        slot.charges =
            (uint8_t)qobject_cast<QSpinBox*>(inventory_->cellWidget((int)s, 4))
                ->value();
        edited.set_inventory(s, slot);
    }
    // The engine scans for the first empty slot, so the count is the leading
    // run of non-empty slots.
    uint8_t used = 0;
    for (size_t s = 0; s < char_off::kInventorySlots; ++s) {
        if (edited.inventory(s).item == 0) break;
        ++used;
    }
    edited.set_byte(char_off::kInvUsed, used);

    for (size_t s = 0; s < char_off::kSpellSlots; ++s) {
        auto* combo = qobject_cast<QComboBox*>(spells_->cellWidget((int)s, 1));
        SpellSlot slot;
        slot.id = (uint8_t)combo->currentData().toInt();
        slot.casts =
            (uint8_t)qobject_cast<QSpinBox*>(spells_->cellWidget((int)s, 2))->value();
        edited.set_spell(s, slot);
    }
    // 0x6a is a plain stored field, not a derived one: the engine leaves it
    // alone when a spell is used up (it only zeroes the slot's id), so
    // recomputing it here would silently drop spells the character still counts.
    edited.set_spell_count((uint8_t)spell_count_->value());

    apply_character_diff(c, baseline_, edited);
}

// ---------------------------------------------------------------------------
// CharacterEditorPanel
// ---------------------------------------------------------------------------

CharacterEditorPanel::CharacterEditorPanel(QWidget* parent) : ToolPanel(parent) {
    auto* root = new QVBoxLayout(this);

    header_ = new QLabel(this);
    header_->setWordWrap(true);
    root->addWidget(header_);

    auto* body = new QHBoxLayout();

    slots_ = new QListWidget(this);
    slots_->setMaximumWidth(220);
    connect(slots_, &QListWidget::currentRowChanged, this,
            &CharacterEditorPanel::on_slot_changed);
    body->addWidget(slots_);

    // The form lives in a scroll area so the tab works on small screens.
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    forms_ = new FormStack(scroll);
    scroll->setWidget(forms_);
    body->addWidget(scroll, 1);

    root->addLayout(body, 1);

    note_ = new QLabel(this);
    note_->setWordWrap(true);
    note_->setText(tr(
        "Editing a field is safe: the integrity checksum is recomputed when you "
        "save, so the game's cheat protection will not flag the file."));
    root->addWidget(note_);

    auto* buttons = new QHBoxLayout();
    save_ = new QPushButton(tr("Save"), this);
    save_as_ = new QPushButton(tr("Save as..."), this);
    auto* reload = new QPushButton(tr("Reload"), this);
    buttons->addWidget(reload);
    buttons->addStretch(1);
    buttons->addWidget(save_as_);
    buttons->addWidget(save_);
    root->addLayout(buttons);

    connect(save_, &QPushButton::clicked, this, &CharacterEditorPanel::on_save);
    connect(save_as_, &QPushButton::clicked, this, &CharacterEditorPanel::on_save_as);
    connect(reload, &QPushButton::clicked, this, &CharacterEditorPanel::on_reload);

    update_header();
}

bool CharacterEditorPanel::load_file(const QString& path) {
    doc_ = CharacterDocument::load(path.toLocal8Bit().constData());
    path_ = path;
    dirty_ = false;
    if (!doc_.ok()) {
        rebuild_forms();
        update_header();
        return false;
    }
    rebuild_forms();
    update_header();
    return true;
}

void CharacterEditorPanel::rebuild_forms() {
    // slots_->clear() emits currentRowChanged(-1) -> on_slot_changed() ->
    // collect_edits(), which would copy the *old* widgets over the document we
    // just loaded.  Drop the stale forms first and suppress collection while
    // the list is being rebuilt.
    slot_forms_.clear();
    rebuilding_ = true;
    slots_->clear();
    while (forms_->count() > 0) {
        QWidget* w = forms_->widget(0);
        forms_->removeWidget(w);
        delete w;
    }

    const size_t count = doc_.character_count();
    for (size_t i = 0; i < count; ++i) {
        const Character* c = doc_.character(i);
        QString label = QString::fromStdString(doc_.slot_label(i));
        if (c && !c->present()) {
            label += tr("  (empty)");
        } else if (c) {
            QString nm = QString::fromLatin1(c->name().c_str());
            label += nm.isEmpty() ? tr("  (empty)") : QStringLiteral("  %1").arg(nm);
        }
        slots_->addItem(label);

        auto* form = new CharacterForm(this);
        if (c) form->load(*c);
        // An empty party slot (present == 0) is a placeholder the engine skips.
        // Editing it would write a character into a slot the game does not show,
        // so keep the form visible but read-only.
        if (c && !c->present()) form->setEnabled(false);
        connect(form, &CharacterForm::changed, this, [this]() {
            if (!dirty_) {
                dirty_ = true;
                update_header();
            }
        });
        forms_->addWidget(form);
        slot_forms_.push_back(form);
    }
    if (count > 0) {
        slots_->setCurrentRow(0);
        forms_->setCurrentIndex(0);
    }
    rebuilding_ = false;
}

void CharacterEditorPanel::on_slot_changed(int index) {
    collect_edits();
    if (index >= 0 && index < (int)forms_->count()) forms_->setCurrentIndex(index);
}

void CharacterEditorPanel::select_slot(int index) {
    if (index >= 0 && index < slots_->count()) slots_->setCurrentRow(index);
}

void CharacterEditorPanel::collect_edits() {
    if (rebuilding_) return;
    for (size_t i = 0; i < slot_forms_.size(); ++i) {
        Character* c = doc_.character(i);
        if (c) slot_forms_[i]->apply(*c);
    }
}

void CharacterEditorPanel::on_save() {
    collect_edits();
    if (!doc_.save()) {
        QMessageBox::warning(this, tr("Save failed"),
                             QString::fromStdString(doc_.error()));
        return;
    }
    dirty_ = false;
    rebuild_forms();
    update_header();
    QMessageBox::information(
        this, tr("Saved"),
        tr("Wrote %1.\nThe integrity checksums were recomputed, so the game's "
           "cheat protection will accept the file.")
            .arg(path_));
    emit file_changed(path_);
}

void CharacterEditorPanel::on_save_as() {
    collect_edits();
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save as"), path_, tr("ROST / save game (*);;All files (*)"));
    if (path.isEmpty()) return;
    if (!doc_.save(path.toLocal8Bit().constData())) {
        QMessageBox::warning(this, tr("Save failed"),
                             QString::fromStdString(doc_.error()));
        return;
    }
    path_ = path;
    dirty_ = false;
    rebuild_forms();
    update_header();
    QMessageBox::information(this, tr("Saved"),
                             tr("Wrote %1 with recomputed checksums.").arg(path_));
    emit file_changed(path_);
}

void CharacterEditorPanel::on_reload() {
    if (!path_.isEmpty()) load_file(path_);
}

void CharacterEditorPanel::update_header() {
    const bool loaded = doc_.ok();
    save_->setEnabled(loaded);
    save_as_->setEnabled(loaded);

    if (!loaded) {
        header_->setText(tr("<b>No file loaded.</b> Use File > Open in the menu "
                            "bar to open a ROST or a save game."));
        note_->setVisible(true);
        return;
    }
    const QString kind = doc_.kind() == DocKind::SaveGame ? tr("save game")
                                                          : tr("ROST roster");
    header_->setText(tr("<b>%1</b> - %2 (%3 character(s)).%4")
                         .arg(path_, kind)
                         .arg(doc_.character_count())
                         .arg(dirty_ ? tr("  Unsaved changes.") : QString()));
    note_->setVisible(true);
}

}  // namespace loftools
