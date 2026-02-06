#include "ShowFaultTable.h"
#include "ui_ShowFaultTable.h"
#include "dbuse.h"
#include <QTimer>
#include <QEvent>
#include <QGroupBox>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QDebug>

ShowFaultTable::ShowFaultTable(QWidget *parent) :
    QWidget(parent),
    ui(new Ui::ShowFaultTable)
{
    ui->setupUi(this);
    initFaulTable();
    if(initDatabase()){
        initComboBoxData();
        initSignalSlots();
        filterFaultData("", "","");
    }
}

ShowFaultTable::~ShowFaultTable()
{
    delete ui;
}

bool ShowFaultTable::initDatabase()
{
    m_dbInstance  = DBuse::getInstance();
    if (nullptr == m_dbInstance)
    {
        qCritical() << "数据库单例对象获取失败，程序退出！";
        return false;
    }

    const bool connOk = m_dbInstance->openConnection();
    if (!connOk)
    {
        qCritical() << "数据库连接失败！";
        return false;
    }
    qInfo() << "数据库连接成功！";

    const bool isDbEmpty = m_dbInstance->isDatabaseEmpty();
    if (isDbEmpty)
    {
        qInfo() << "当前数据库是空库，无任何数据表，开始执行建表操作...";
        const bool createOk = m_dbInstance->createAllTables();
        if (createOk)
        {
            qInfo() << "所有数据表创建成功！";
            m_dbInstance->insertTestData();
        }
        else
        {
            qCritical() << "数据表创建失败！";
        }
    }
    else
    {
        qInfo() << "当前数据库已存在数据表，无需重复建表";
    }
    return true;
}

void ShowFaultTable::initFaulTable()
{
    const QStringList headers = {
        "序号", "名称", "故障现象", "故障原因",
        "维修", "可能性", "权重"
    };
    QTableWidget* table = ui->tableWidget_2;

    // 基础配置
    table->setColumnCount(headers.size() + 1);
    table->setHorizontalHeaderLabels(headers);
    table->setColumnHidden(7, true); // 隐藏ID列

    // 性能优化：关闭冗余特性
//    table->setAnimated(false);
    table->setMouseTracking(false);
    table->horizontalHeader()->setHighlightSections(false);

    // 交互配置
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(36);

    // 初始化自定义委托（核心优化：替代cellWidget）
    m_possibilityDelegate = new PossibilityDelegate(this);
    table->setItemDelegateForColumn(5, m_possibilityDelegate);

    // 表头尺寸配置：仅首次初始化，避免频繁计算
    table->horizontalHeader()->setStretchLastSection(true);
}

void ShowFaultTable::initComboBoxData()
{
    ui->cboVehicle_2->clear();
    ui->cboEquipment_2->clear();

    ui->cboVehicle_2->addItem("请选择车型", QVariant(""));
    ui->cboEquipment_2->addItem("请选择设备", QVariant(""));
    ui->cboEquipment_2->setEnabled(false);

    bool vehicleLoadOk = loadVehicleData();
    if (vehicleLoadOk) {
        qInfo() << "下拉框-车型数据加载成功！";
    } else {
        qWarning() << "下拉框-车型数据加载失败！";
    }
}

bool ShowFaultTable::loadVehicleData()
{
    if (!m_dbInstance || !m_dbInstance->openConnection()) {
        qCritical() << "[车型加载] 数据库未连接！";
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database(m_dbInstance->getConnName());
    QSqlQuery query(db);
    const QString sql = "SELECT DISTINCT vehicle_name FROM vehicle ORDER BY vehicle_name;";

    if (!query.exec(sql)) {
        qCritical() << "[车型加载] 查询失败：" << query.lastError().text();
        return false;
    }

    int loadCount = 0;
    while (query.next()) {
        const QString vehicleName = query.value("vehicle_name").toString().trimmed();
        if (!vehicleName.isEmpty()) {
            ui->cboVehicle_2->addItem(vehicleName, vehicleName);
            loadCount++;
        }
    }

    if (loadCount == 0) {
        qWarning() << "[车型加载] 车型表无有效数据！";
        return false;
    }

    qInfo() << "[车型加载] 成功加载" << loadCount << "条车型数据";
    return true;
}

void ShowFaultTable::initSignalSlots()
{
    connect(ui->cboVehicle_2, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ShowFaultTable::onVehicleChanged);
    connect(ui->cboEquipment_2, &QComboBox::currentTextChanged, this, &ShowFaultTable::onComboBoxChanged);
    connect(ui->lineEdit_2, &QLineEdit::textChanged, this, &ShowFaultTable::onComboBoxChanged);
}

void ShowFaultTable::onVehicleChanged(int index)
{
    if(index == 0)
    {
        ui->cboEquipment_2->clear();
        ui->cboEquipment_2->addItem("请选择设备", QVariant(""));
        ui->cboEquipment_2->setEnabled(false);
        ui->lineEdit_2->clear();
        filterFaultData("", "", "");
        return;
    }

    QString vehicleName = ui->cboVehicle_2->currentData().toString().trimmed();
    loadEquipmentDataByVehicle(vehicleName);
    filterFaultData(vehicleName, "", "");
}

void ShowFaultTable::filterFaultData(const QString &vehicle, const QString &equipment, const QString &faultPhenomenon)
{
    if (!m_dbInstance || !m_dbInstance->openConnection()) {
        qCritical() << "[故障筛选] 数据库未连接！";
        return;
    }

    QSqlDatabase db = QSqlDatabase::database(m_dbInstance->getConnName());
    QSqlQuery query(db);
    QList<QVariant> params;

    QString sql = R"(
        SELECT fep.part_id, fep.part_name, fe.fault_phenomenon,
               fep.fault_reason, fep.repair_suggest, fep.fault_probability
        FROM vehicle v
        INNER JOIN fault_equipment fe ON v.vehicle_id = fe.vehicle_id
        INNER JOIN fault_equipment_part fep ON fe.equipment_id = fep.equipment_id
        WHERE 1=1
    )";

    if (!vehicle.isEmpty()) {
        sql += " AND v.vehicle_name = ?";
        params.append(vehicle);
    }
    if (!equipment.isEmpty()) {
        sql += " AND fe.equipment_name = ?";
        params.append(equipment);
    }
    if (!faultPhenomenon.isEmpty()) {
        sql += " AND fe.fault_phenomenon LIKE ?";
        params.append(QString("%%1%").arg(faultPhenomenon));
    }

    sql += " ORDER BY fep.fault_probability DESC ";

    // 预编译SQL，提升重复查询性能
    query.prepare(sql);
    for (int i = 0; i < params.size(); ++i) {
        query.bindValue(i, params.at(i));
    }

    if (!query.exec()) {
        qCritical() << "[故障筛选] 查询失败：" << query.lastError().text();
        qCritical() << "SQL语句：" << sql;
        return;
    }

    renderFaultTable(query);
}

bool ShowFaultTable::loadEquipmentDataByVehicle(const QString &vehicleName)
{
    if (!m_dbInstance || !m_dbInstance->openConnection() || vehicleName.trimmed().isEmpty()) {
        qCritical() << "[联动加载设备] 参数或数据库异常！";
        return false;
    }

    ui->cboEquipment_2->clear();
    ui->cboEquipment_2->addItem("请选择设备", QVariant(""));
    ui->cboEquipment_2->setEnabled(true);

    QSqlDatabase db = QSqlDatabase::database(m_dbInstance->getConnName());
    QSqlQuery query(db);
    const QString sql = R"(
        SELECT DISTINCT fe.equipment_name
        FROM fault_equipment fe
        INNER JOIN vehicle v ON fe.vehicle_id = v.vehicle_id
        WHERE v.vehicle_name = ?
        ORDER BY fe.equipment_name
    )";

    query.prepare(sql);
    query.bindValue(0, vehicleName.trimmed());

    if (!query.exec()) {
        qCritical() << "[联动加载设备] 查询失败：" << query.lastError().text();
        return false;
    }

    int loadCount = 0;
    while (query.next()) {
        const QString equipName = query.value("equipment_name").toString().trimmed();
        if (!equipName.isEmpty()) {
            ui->cboEquipment_2->addItem(equipName, equipName);
            loadCount++;
        }
    }

    if (loadCount == 0) {
        qWarning() << "[联动加载设备] 车型【" << vehicleName << "】暂无关联故障设备！";
        return false;
    }

    qInfo() << "[联动加载设备] 车型【" << vehicleName << "】成功加载" << loadCount << "条设备数据";
    return true;
}

void ShowFaultTable::renderFaultTable(QSqlQuery &query)
{
    QTableWidget* table = ui->tableWidget_2;
    const int COL_POSSIBILITY = 5;
    const int COL_WEIGHT = 6;
    const int COL_PART_ID =7;

    // 冻结视图，批量更新，减少重绘
    table->setUpdatesEnabled(false);
    table->clearContents();
    table->setRowCount(0);

    int row = 0;
    // 预查询是否有数据，提前判断
    if(!query.first()){
        qInfo() << "未查询到匹配的故障数据";
        table->setUpdatesEnabled(true);
        return;
    }
    // 回到查询起始位置
    query.seek(-1);

    while (query.next()) {
        table->insertRow(row);
        QString partId = query.value("part_id").toString().trimmed();

        // 设置单元格数据
        table->setItem(row, 0, new QTableWidgetItem(QString::number(row + 1)));
        table->setItem(row, 1, new QTableWidgetItem(query.value("part_name").toString().trimmed()));
        table->setItem(row, 2, new QTableWidgetItem(query.value("fault_phenomenon").toString().trimmed()));
        table->setItem(row, 3, new QTableWidgetItem(query.value("fault_reason").toString().trimmed()));
        table->setItem(row, 4, new QTableWidgetItem(query.value("repair_suggest").toString().trimmed()));

        // 概率列：仅设置数据，委托自动渲染
        bool convertOk = false;
        int possibilityValue = query.value("fault_probability").toInt(&convertOk);
        int displayVal = convertOk && possibilityValue >=0 && possibilityValue <=100 ? possibilityValue : -1;
        table->setItem(row, COL_POSSIBILITY, new QTableWidgetItem(QString::number(displayVal)));

        // 权重列与隐藏ID列
        table->setItem(row, COL_WEIGHT, new QTableWidgetItem("暂无数据"));
        table->setItem(row, COL_PART_ID, new QTableWidgetItem(partId));

        // 统一设置文本居中
        for (int col = 0; col < table->columnCount(); ++col) {
            QTableWidgetItem *item = table->item(row, col);
            if(item){
                item->setTextAlignment(Qt::AlignCenter);
            }
        }
        row++;
    }

    // 优化列宽：仅调整一次，避免重复计算
    table->resizeColumnsToContents();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);

    // 恢复视图更新
    table->setUpdatesEnabled(true);
}

void ShowFaultTable::onComboBoxChanged()
{
    QString vehicle = ui->cboVehicle_2->currentIndex() > 0 ?
                      ui->cboVehicle_2->currentData().toString().trimmed() : "";

    QString equipment = ui->cboEquipment_2->currentIndex() > 0 ?
                        ui->cboEquipment_2->currentData().toString().trimmed() : "";

    const QString faultPhenomenon  = ui->lineEdit_2->text().trimmed();
    filterFaultData(vehicle, equipment, faultPhenomenon);
}
