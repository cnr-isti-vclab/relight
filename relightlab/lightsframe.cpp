#include "lightsframe.h"
#include "relightapp.h"
#include "domepanel.h"
#include "lightgeometry.h"

#include <QVBoxLayout>
#include <QRadioButton>
#include <QButtonGroup>
#include <QPushButton>
#include <QLabel>
#include <QTabWidget>
#include <QTabBar>
#include <QFileDialog>
#include <QDoubleSpinBox>
#include <QScrollArea>
#include <QMessageBox>

LightsFrame::LightsFrame() {
	QHBoxLayout *page = new QHBoxLayout(this);
	QVBoxLayout *content = new QVBoxLayout;
	page->addStretch(1);
	page->addLayout(content, 5);
	page->addStretch(1);

	content->addWidget(new QLabel("<h2>Lights direction setup</h2>"));
	content->addSpacing(30);

	//content->addWidget(sphere_panel = new SpherePanel(this));
	//content->addSpacing(30);

	content->addWidget(dome_panel = new DomePanel(this));
	content->addSpacing(30);

	geometry = new LightsGeometry(this);
	content->addWidget(geometry);

	content->addStretch();

//	connect(sphere_panel, SIGNAL(updated()), geometry, SLOT(setFromSpheres()));
	connect(dome_panel, SIGNAL(updated()), geometry, SLOT(init()));
	connect(dome_panel, SIGNAL(useSpheres()), this, SLOT(updateSphere()));
}

void LightsFrame::clear() {
//	sphere_panel->clear();
}

void LightsFrame::updateSphere() {
	Project &project = qRelightApp->project();
	if(project.spheres.size() == 0) {
		QMessageBox::warning(this, "No spheres defined",
			"There are no reflective spheres defined for this project.\n"
			"Please add reflective spheres in the Spheres tab before computing light directions.");
		return;
	}
	try {
		geometry->setFromSpheres();
	} catch(QString error) {
		QMessageBox::critical(this, "Could not compute light directions", error);
		return;
	}
	geometry->init();
}

void LightsFrame::init() {
//	bool useSphere = qRelightApp->project().spheres.size();

//	sphere_panel->init();
	dome_panel->init();
	geometry->init();
}
void LightsFrame::setPixelSize() {
	geometry->image_width->setValue(qRelightApp->project().dome.imageWidth);
}

void LightsFrame::skipChanged() {
	// Recompute dome if using spheres
	Dome &dome = qRelightApp->project().dome;
	if(dome.lightSource == Dome::FROM_SPHERES) {
		// Validate spheres still exist before recomputing
		if(qRelightApp->project().spheres.size() == 0) {
			QMessageBox::warning(this, "No spheres available",
				"Light directions were computed from spheres, but no spheres are defined.\n"
				"Please add spheres or load light directions from a dome/LP file.");
			return;
		}
		try {
			geometry->setFromSpheres();
		} catch(QString error) {
			QMessageBox::critical(this, "Could not recompute light directions", error);
		}
	}
	geometry->init();
}

